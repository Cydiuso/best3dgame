"""Local quality checks for best3dgame and an optional trusted project."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == 'nt'
EXE = '.exe' if WINDOWS else ''
TESTS = ('test_humanoid', 'test_model_motion', 'test_character_actions', 'test_screen_ground',
         'test_screen_music', 'test_bullet_holes', 'test_discovery',
         'test_screen_buttons', 'test_logic', 'test_projects', 'test_script')
SUMMARY = re.compile(r'(\d+) frames, (\d+) validation errors, ([\d.]+) ms per frame '
                     r'\(second half, longest ([\d.]+) ms\), GPU ([-\d.]+) ms')


def timings(log, frames):
    match = SUMMARY.search(log)
    if not match or int(match[1]) != frames or int(match[2]):
        raise ValueError('Missing or unsuccessful frame summary')
    gpu = re.search(r'^GPU: (.+)$', log, re.M)
    size = re.search(r'^Swapchain: (\d+ x \d+)', log, re.M)
    if not gpu or not size:
        raise ValueError('Missing GPU or swapchain identification')
    return dict(gpu=gpu[1], resolution=size[1], frame_ms=float(match[3]),
                longest_ms=float(match[4]), gpu_ms=float(match[5]))


def capture(path, previous, project, scenario):
    from PIL import Image, ImageChops, ImageStat
    with Image.open(path) as source:
        image = source.convert('RGB')
    image.save(path.with_suffix('.png'))
    if image.size != (1280, 720) or max(ImageStat.Stat(image).stddev) < 3:
        raise ValueError(f'Unexpected dimensions or blank capture: {path}')
    # Compare stable UI elements only. The rest of a generated world can change every run.
    metrics = {}
    if 'region' in scenario:
        reference = (project/scenario['reference']).resolve()
        if not reference.is_relative_to(project) or not reference.is_file():
            raise ValueError(f'Invalid project reference: {reference}')
        box = tuple(scenario['region'])
        if not (0 <= box[0] < box[2] <= image.width and 0 <= box[1] < box[3] <= image.height):
            raise ValueError(f'Invalid reference region: {box}')
        with Image.open(reference) as source:
            expected = source.convert('RGB').resize(image.size)
        delta = ImageChops.difference(image.crop(box), expected.crop(box))
        error = round(sum(ImageStat.Stat(delta).mean) / 3, 3)
        metrics['region_error'] = error
        if error > scenario['max_error']:
            raise ValueError(f'{path.stem}: expected UI region differs from {reference.name} by {error}')
    if previous:
        with Image.open(previous / path.with_suffix('.png').name) as old:
            if old.size != image.size:
                raise ValueError('Screenshot sizes differ')
            delta = ImageChops.difference(image, old.convert('RGB'))
            delta.save(path.with_suffix('.diff.png'))
            metrics['mean_pixel_delta'] = round(sum(ImageStat.Stat(delta).mean) / 3, 3)
    return metrics


def display_flags(visual, visible_perf):
    return [] if visible_perf and not visual else ['--hidden']


def compare_perf(before, after, tolerance):
    for key in ('mode', 'gpu', 'resolution', 'workload'):
        if before[key] != after[key]:
            raise ValueError(f'Incompatible performance baseline ({key})')
    if after['median_ms'] > before['median_ms'] * (1 + tolerance / 100):
        raise ValueError(f'Frame time regression above {tolerance}%')


def together(jobs, workers):
    """Run independent checks at the same time. All of them finish, then the first failure counts."""
    with ThreadPoolExecutor(max_workers=workers) as pool:
        running = [pool.submit(*job) for job in jobs]
        return [job.result() for job in running]


def own_python():
    """The environment of tools/setup.py, if this Python has no Pillow: start again with that one."""
    python = ROOT/'build/venv'/('Scripts/python.exe' if WINDOWS else 'bin/python')
    if not importlib.util.find_spec('PIL') and python.is_file() and Path(sys.prefix) != ROOT/'build/venv':
        sys.exit(subprocess.run([python, *sys.argv], check=False).returncode)


def compiler():
    """Windows: cl and cmake of Visual Studio on the PATH, also when this is no developer shell."""
    if not WINDOWS or shutil.which('cl'):
        return
    installer = Path(os.environ.get('ProgramFiles(x86)', r'C:\Program Files (x86)'))/'Microsoft Visual Studio/Installer'
    if not (installer/'vswhere.exe').is_file():
        return
    os.environ['PATH'] = f'{installer};' + os.environ['PATH']
    studio = subprocess.run([installer/'vswhere.exe', '-latest', '-products', '*', '-requires',
                             'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'],
                            capture_output=True, text=True, check=False).stdout.strip()
    if not studio:
        return
    shell = subprocess.run(f'cmd /c call "{studio}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul && set',
                           capture_output=True, text=True, errors='replace', check=False).stdout
    os.environ.update(line.split('=', 1) for line in shell.splitlines() if '=' in line[1:])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--project', type=Path, help='Trusted checkout containing project.txt')
    parser.add_argument('--only', nargs='+', choices=('check', 'visual', 'perf'), default=['check','visual','perf'])
    parser.add_argument('--visible-perf', action='store_true', help='Open visible windows for on-screen benchmarks')
    parser.add_argument('--baseline', type=Path, help='Previous report directory on this machine')
    parser.add_argument('--max-ms', type=float, default=16.67, help='Median frame budget')
    parser.add_argument('--tolerance', type=float, default=15, help='Allowed percent slower than baseline')
    parser.add_argument('--runs', type=int, default=3, help='Benchmark repetitions')
    args = parser.parse_args()
    own_python()
    compiler()
    tempfile.tempdir = str(Path(tempfile.gettempdir()).resolve()) # (Windows may give the short form NAME~1)
    if args.runs < 1 or args.max_ms <= 0 or args.tolerance < 0:
        parser.error('Invalid benchmark limits')
    project = args.project.resolve() if args.project else None
    if project and not (project/'project.txt').is_file():
        parser.error('Expected a project directory containing project.txt')
    build = ROOT/'build'/('Release' if WINDOWS else 'linux-Release')
    if not (build/'CMakeCache.txt').exists():
        parser.error('Configure the engine Release build first (build.sh or build.bat)')
    folder = ROOT/'build'/'quality'
    folder.mkdir(exist_ok=True)
    label = project.name if project else 'engine'
    if project: # (the engine finds the files of a project by the name in project.txt, not by that of the checkout)
        named = re.search(r'^name "([^"]+)"', (project/'project.txt').read_text(encoding='utf-8'), re.M)
        label = named.group(1) if named else label
    out = Path(tempfile.mkdtemp(prefix=label+'-', dir=folder))
    print('Quality report:', out, flush=True)
    report = {'project': label, 'checks': [], 'captures': {}, 'passed': False}

    with tempfile.TemporaryDirectory(prefix='b3d-qa-') as tmp:
        work = Path(tmp)
        env = dict(os.environ, XDG_DATA_HOME=tmp, XDG_CONFIG_HOME=tmp, LOCALAPPDATA=tmp)
        def run(name, cmd, cwd=ROOT, timeout=180):
            print('Running', name, flush=True)
            log = out/(name+'.log')
            with log.open('wb') as stream:
                result = subprocess.run(cmd, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT,
                                        timeout=timeout, check=False)
            text = log.read_text(encoding='utf-8', errors='replace')
            if result.returncode or re.search(r'ERROR:|UI script: unknown |cannot be loaded|[1-9]\d* validation errors', text):
                raise RuntimeError(f'{name} failed. See {log}\n{text[-900:]}')
            report['checks'].append(name)
            return text

        try:
            if 'check' in args.only:
                run('workflow', [sys.executable, '-B', 'tools/test_quality.py'])
            targets = list(TESTS) if 'check' in args.only else []
            if 'visual' in args.only or 'perf' in args.only:
                targets.append('best3dgame')
            run('build', ['cmake', '--build', build, '--config', 'Release', '--parallel', '6',
                          '--target', *targets], timeout=1200)
            if 'check' in args.only:
                jobs = [(run, target, [build/(target+EXE)]) for target in TESTS]
                if project:
                    python_test = project/'tools/test_project.py'
                    if python_test.is_file():
                        jobs.append((run, 'project', [sys.executable, '-B', python_test], project))
                    jolt = build/'_deps/joltphysics-build'
                    def native(source): # tools/NAME_test.cpp of the project: compile and run it there
                        folder = work/source.stem # (cl.exe leaves its object file where it runs)
                        folder.mkdir()
                        game_test = folder/(source.stem+EXE)
                        if WINDOWS:
                            cmd = ['cl', '/nologo', '/EHsc', '/std:c++20', '/utf-8', '/MD', '/O2',
                                   '/I'+str(ROOT/'src'), source, build/'b3d_common.lib', jolt/'Jolt.lib', build/'luau.lib',
                                   'ws2_32.lib', 'iphlpapi.lib', 'shell32.lib', 'user32.lib', 'advapi32.lib', '/Fe:'+str(game_test)]
                        else:
                            cmd = [os.environ.get('CXX','c++'), '-std=c++20', '-O1', '-I'+str(ROOT/'src'),
                                   source, build/'libb3d_common.a', jolt/'libJolt.a', build/'libluau.a', '-pthread', '-o', game_test]
                        run('compile-'+source.stem, cmd, folder)
                        run(source.stem, [game_test], project)
                    jobs += [(native, source) for source in sorted((project/'tools').glob('*_test.cpp'))]
                together(jobs, 6)
            config = {}
            if project and ('visual' in args.only or 'perf' in args.only):
                config_path = project/'tools/quality.json'
                if config_path.is_file():
                    config = json.loads(config_path.read_text(encoding='utf-8'))
                # Copy runtime content only. A test world can never write to the checkout.
                shutil.copytree(project, work/'best3dgame/projects'/label,
                                ignore=shutil.ignore_patterns('.git', '.claude', '.agents', '.codex',
                                                             'artworks', 'docs', 'source', 'tools', 'build'))
            def play(name, scenario, visual):
                frames = int(scenario.get('frames', 180 if visual else 600))
                ui = scenario.get('ui', '')
                if not project: # (plants at fixed spots around the pond of a landscape from the seed)
                    shutil.copytree(ROOT/'tools/testprojects/landscape', work/'best3dgame/projects/Testlandschaft',
                                    dirs_exist_ok=True)
                cmd = [build/('best3dgame'+EXE), '--frames', str(frames), '--seed', '1337',
                       '--lang', scenario.get('lang', 'en'), '--novsync', '--render-scale', '100',
                       '--shading', '1', '--shadows', '2']
                if project:
                    cmd += ['--project', label, '--world', work/name, '--match']
                else:
                    # (plants at fixed spots around a pond, without rules)
                    cmd += ['--project', ROOT/'tools/testprojects/landscape', '--alone', '--time', '13', '--stop-npcs']
                if ui:
                    cmd += ['--ui', ui]
                cmd += display_flags(visual, args.visible_perf)
                if visual:
                    cmd += ['--screenshot', out/(name+'.bmp')]
                log = run(name, cmd)
                if project and f'Project "{label}" from ' not in log:
                    raise ValueError(f'{name} did not load {label}')
                if ui and [step.strip() for step in ui.split(';') if step.strip()] != re.findall(r'^UI script: (.+)$', log, re.M):
                    raise ValueError(f'{name} did not finish its input script')
                return timings(log, frames)

            if 'visual' in args.only:
                shots = config.get('visual', {'default': {}})
                if not shots:
                    raise ValueError('No visual scenarios')
                if not all(re.fullmatch('[a-z][a-z0-9_-]*', name) for name in shots):
                    raise ValueError('Invalid capture name')
                def shoot(name, scenario): # (fixed 1/60 s per frame: others running beside it change no pixel)
                    info = play('shot-'+name, scenario, True)
                    info.update(capture(out/('shot-'+name+'.bmp'), args.baseline, project, scenario))
                    info['scenario'] = scenario
                    report['captures'][name] = info
                together([(shoot, name, scenario) for name, scenario in shots.items()], 3)
            if 'perf' in args.only:
                scenario = config.get('perf', {})
                runs = [play('bench-'+str(i+1), scenario, False) for i in range(args.runs)]
                if len({(r['gpu'], r['resolution']) for r in runs}) != 1:
                    raise ValueError('Benchmark GPU or resolution changed')
                mode = 'visible' if args.visible_perf else 'offscreen'
                perf = dict(mode=mode, gpu=runs[0]['gpu'], resolution=runs[0]['resolution'],
                            workload=dict(project=label, scenario=scenario, build='Release', seed=1337, render_scale=100, shading=1, shadows=2), samples=runs,
                            median_ms=median(r['frame_ms'] for r in runs),
                            worst_ms=max(r['longest_ms'] for r in runs))
                report['performance'] = perf
                print(f"{mode} median {perf['median_ms']} ms, longest {perf['worst_ms']} ms on {perf['gpu']}")
                if args.baseline:
                    prior = json.loads((args.baseline/'report.json').read_text(encoding='utf-8'))
                    compare_perf(prior['performance'], perf, args.tolerance)
                if perf['median_ms'] > args.max_ms:
                    raise ValueError(f'Frame budget exceeded ({args.max_ms} ms)')
            report['passed'] = True
        except Exception as exc:
            report['error'] = str(exc)
            raise
        finally:
            (out/'report.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')


if __name__ == '__main__':
    main()
