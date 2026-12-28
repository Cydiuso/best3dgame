"""The short way to a test or a picture while working (docs/quality.md; the full gate is tools/quality.py).

  python tools/dev.py test [CASE ...] [--all] [--engine]   tests of the project; without a project those of the engine
  python tools/dev.py shot NAME [--scene S] [--ui STEPS]   a picture of the game (--film FIRST EVERY COUNT: of a movement)
  python tools/dev.py editor NAME [--script STEPS]         a picture of the editor
  python tools/dev.py online NAME [--ui STEPS] [--ui2 ...]  a dedicated server and two players, a picture of each

--project PATH names the project; without it the current folder counts, if it is one. Game and editor get a copy of the
project and data folders of their own: nothing here writes into the checkout or into what the user plays. Pictures and
logs lie in build/dev/PROJECT/.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

import quality
from quality import EXE, ROOT, TESTS, WINDOWS

IGNORED = ('.git', '.claude', '.agents', '.codex', 'artworks', 'docs', 'source', 'tools', 'build')
FAULT = re.compile(r'ERROR|error:|unknown|cannot be loaded|aborted|too long|[1-9]\d* validation errors', re.I)
HARMLESS = re.compile(r'\b0 errors|\b0 validation errors')


class Turn:
    """One test run at a time per project: a second one waits. The system lets go of the lock when a run is killed."""
    def __init__(self, path):
        self.file = open(path, 'a+', encoding='utf-8')

    def take(self):
        try:
            if WINDOWS:
                import msvcrt
                self.file.seek(1 << 20) # (a byte far behind the text: Windows bars others from reading what is locked)
                msvcrt.locking(self.file.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(self.file, fcntl.LOCK_EX | fcntl.LOCK_NB)
            return True
        except OSError:
            return False

    def __enter__(self):
        if not self.take():
            self.file.seek(0)
            print('Waiting: another run is still going on -', self.file.read().strip(), flush=True)
            while not self.take():
                time.sleep(0.5)
        self.file.seek(0)
        self.file.truncate()
        self.file.write(time.strftime('since %H:%M:%S: ') + ' '.join(sys.argv[1:]))
        self.file.flush()

    def __exit__(self, *_):
        self.file.close()


def release():
    return ROOT/'build'/('Release' if WINDOWS else 'linux-Release')


def build_engine(targets):
    result = subprocess.run(['cmake', '--build', release(), '--config', 'Release', '--parallel', '8', '--target', *targets],
                            capture_output=True, text=True, errors='replace', check=False)
    if result.returncode:
        lines = [line for line in result.stdout.splitlines() if re.search('error|FAILED', line)]
        sys.exit('The engine does not build:\n' + '\n'.join(lines[:20] or [result.stdout[-2000:], result.stderr[-1000:]]))


def compiled(project, source, out):
    """The test program of tools/NAME_test.cpp. Its name says what it was made from: the same sources need no new one,
    and one that still runs is in nobody's way."""
    build = release()
    libraries = ([build/'b3d_common.lib', build/'_deps/joltphysics-build/Jolt.lib', build/'luau.lib'] if WINDOWS else
                 [build/'libb3d_common.a', build/'_deps/joltphysics-build/libJolt.a', build/'libluau.a'])
    made_of = hashlib.sha256()
    for path in [source, *sorted((project/'tools').glob('*.h'))]:
        made_of.update(path.read_bytes())
    for path in libraries:
        made_of.update(f'{path.stat().st_mtime_ns} {path.stat().st_size}'.encode())
    program = out/f'{source.stem}-{made_of.hexdigest()[:12]}{EXE}'
    if program.is_file():
        return program
    folder = out/source.stem # (cl.exe leaves its object file where it runs)
    folder.mkdir(exist_ok=True)
    fresh = folder/f'new{EXE}' # (named at the end: a compiler that was stopped leaves no half program)
    if WINDOWS:
        command = ['cl', '/nologo', '/EHsc', '/std:c++20', '/utf-8', '/MD', '/O2', f'/I{ROOT/"src"}', source, *libraries,
                   'ws2_32.lib', 'iphlpapi.lib', 'shell32.lib', 'winmm.lib', 'user32.lib', 'advapi32.lib', f'/Fe:{fresh}']
    else:
        command = [os.environ.get('CXX', 'c++'), '-std=c++20', '-O1', f'-I{ROOT/"src"}', source, *libraries, '-pthread', '-o', fresh]
    result = subprocess.run(command, cwd=folder, capture_output=True, text=True, errors='replace', check=False)
    if result.returncode:
        raise RuntimeError('does not compile\n' + '\n'.join(
            line for line in (result.stdout + result.stderr).splitlines() if 'error' in line)[:3000])
    for old in out.glob(f'{source.stem}-*{EXE}'):
        try:
            old.unlink()
        except OSError:
            pass # (it still runs)
    fresh.replace(program)
    return program


def test(args, project, out):
    started = time.monotonic()
    jobs = {} # name: what returns (passed, text to show)

    def program(name, command, cwd):
        start = time.monotonic()
        result = subprocess.run(command, cwd=cwd, capture_output=True, text=True, encoding='utf-8', errors='replace', check=False)
        text = result.stdout + result.stderr
        (out/f'test-{name}.log').write_text(text, encoding='utf-8')
        cases = re.findall(r'^ok \w+', text, re.M)
        done = f'{time.monotonic() - start:.0f} s' + (f', {len(cases)} cases' if cases else '')
        if result.returncode == 0:
            left_out = re.findall(r'^Left out: .*$', text, re.M)
            return True, '; '.join([done, *left_out])
        failed = re.findall(r'^(?:FAIL|Game test:|Logic: .*(?:aborted|error)|AssertionError|FAILED|ERROR|\S*error).*$', text, re.M | re.I)
        return False, done + '\n    ' + '\n    '.join((failed or text.splitlines()[-12:])[:20])

    engine = args.engine or not project
    if engine or list((project/'tools').glob('*_test.cpp')):
        quality.compiler()
        build_engine([*(TESTS if engine else ()), 'b3d_common'])
    if engine:
        for name in TESTS:
            jobs[name] = lambda name=name: program(name, [release()/(name+EXE)], ROOT)
        jobs['languages'] = lambda: program('languages', [sys.executable, '-B', 'tools/lang.py'], ROOT)
        jobs['workflow'] = lambda: program('workflow', [sys.executable, '-B', 'tools/test_quality.py'], ROOT)
    if project:
        sources = sorted((project/'tools').glob('*_test.cpp'))
        headers = ''.join(path.read_text(encoding='utf-8') for path in [*sources, *(project/'tools').glob('*.h')])
        staged = '"--quick"' in headers # the programs of the project know --quick and --list (docs/quality.md)
        if args.cases and not staged:
            sys.exit('The test programs of this project know no single cases')

        # Compiled beside each other, run one after the other: each uses many threads, and scripts have limits in real time
        one = threading.Lock()

        def native(source):
            exe = compiled(project, source, out)
            options = []
            if args.cases:
                there = subprocess.run([exe, '--list'], cwd=project, capture_output=True, text=True, check=True).stdout.split()
                options = [case for case in args.cases if case in there]
                known.update(options)
                if not options:
                    return True, 'none of these cases'
            elif staged and not args.all:
                options = ['--quick']
            with one:
                return program(source.stem, [exe, *options], project)
        known = set()
        for source in sources:
            jobs[source.stem] = lambda source=source: native(source)
        if not args.cases and (project/'tools/test_project.py').is_file():
            jobs['project'] = lambda: program('project', [sys.executable, '-B', project/'tools/test_project.py'], project)

    def job(name):
        try:
            passed, text = jobs[name]()
        except Exception as error:
            passed, text = False, str(error)
        print('ok  ' if passed else 'FAIL', name+':', text, flush=True)
        return passed
    with ThreadPoolExecutor(max_workers=6) as pool:
        passed = list(pool.map(job, jobs))
    if project and args.cases and (missing := set(args.cases) - known):
        print('FAIL no such case:', ', '.join(sorted(missing)))
        passed.append(False)
    kind = 'cases' if args.cases else 'everything' if args.all or not project else 'quick (before a commit: --all)'
    print(f'DONE {kind}: {"all passed" if all(passed) else f"{passed.count(False)} FAILED"}, {time.monotonic() - started:.0f} s, logs in {out}')
    return 0 if all(passed) else 1


def contact_sheet(frames, target, columns=4):
    """The pictures side by side, for a look at a movement."""
    from PIL import Image
    pictures = [Image.open(path).convert('RGB') for path in frames]
    width = 480 if len(pictures) > 2 else 800
    pictures = [p.resize((width, p.height * width // p.width), Image.LANCZOS) for p in pictures]
    columns = min(columns, len(pictures))
    rows = -(-len(pictures) // columns)
    sheet = Image.new('RGB', (columns * (width + 4) - 4, rows * (pictures[0].height + 4) - 4))
    for i, picture in enumerate(pictures):
        sheet.paste(picture, (i % columns * (width + 4), i // columns * (picture.height + 4)))
    sheet.save(target)


def scene_named(project, wanted):
    """The scene meant by a name or a part of it that fits only one ("03"): a wrong one would show another map."""
    folder = project / 'scenes'
    if not folder.is_dir():
        return wanted
    names = sorted(entry.name for entry in folder.iterdir() if entry.is_dir())
    fitting = [name for name in names if name.lower() == wanted.lower()] or \
        [name for name in names if wanted.lower() in name.lower()]
    if len(fitting) != 1:
        sys.exit(f'No single scene fits "{wanted}". Scenes: {", ".join(names)}')
    return fitting[0]


def picture(args, project, out, label):
    from PIL import Image
    if args.scene and project:
        args.scene = scene_named(project, args.scene)
    build = ROOT/'build'/('Debug' if WINDOWS else 'linux-Debug') if args.debug else release()
    editor = args.command == 'editor'
    preset = {}
    if project and not editor and (project/'tools/quality.json').is_file():
        preset = json.loads((project/'tools/quality.json').read_text(encoding='utf-8')).get('visual', {}).get(args.name, {})
    steps = (args.script if editor else args.ui) or preset.get('ui', '')
    # Without a number: long enough for all the steps and for what they opened to settle
    frames = args.frames or preset.get('frames') or 240 + sum(map(int, re.findall(r'\bwait (\d+)', steps)))
    with tempfile.TemporaryDirectory(prefix='b3d-dev-', ignore_cleanup_errors=True) as folder:
        work = Path(folder).resolve() # (Windows may give the short form NAME~1)
        env = dict(os.environ, XDG_DATA_HOME=str(work), XDG_CONFIG_HOME=str(work/'config'), LOCALAPPDATA=str(work))
        if project:
            shutil.copytree(project, work/'best3dgame/projects'/label, ignore=shutil.ignore_patterns(*IGNORED))
        shots = work/'shots'
        shots.mkdir()
        command = [build/(('best3dgame_editor' if editor else 'best3dgame')+EXE), '--hidden', '--lang', args.lang or preset.get('lang', 'en'),
                   '--frames', str(frames), '--screenshot', shots/'shot.bmp']
        if project:
            command += ['--project', label]
        if editor:
            if not re.search(r'\bplay\b', steps): # (a game that runs in the editor needs real time)
                command.append('--novsync')
            script = [f'open {args.scene}', 'wait 40'] if args.scene else []
            script += [steps] if steps else []
            command += ['--script', '; '.join(script)] if script else []
        else:
            command += ['--novsync', '--random', str(args.random), '--test-size', *map(str, args.size)]
            command += ['--match'] if project else []
            command += [] if args.title else ['--world', work/'world'] # (with a world the game begins at once)
            command += ['--try-scene', args.scene] if args.scene else []
            command += ['--ui', steps] if steps else []
        if args.film:
            command += ['--screenshot-from', str(args.film[0])]
            command[command.index('--frames')+1] = str(args.film[0] + args.film[1] * args.film[2])
        start = time.monotonic()
        command += args.flags.split() if args.flags else []
        log = out/f'{args.name}.log'
        with log.open('wb') as stream:
            try:
                code = subprocess.run(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT, timeout=args.timeout, check=False).returncode
            except subprocess.TimeoutExpired:
                code = f'stopped after {args.timeout} s'
        text = log.read_text(encoding='utf-8', errors='replace')
        for line in dict.fromkeys(re.findall(r'^\d+ frames,.*$', text, re.M)):
            print(line)
        faults = [line for line in dict.fromkeys(text.splitlines()) if FAULT.search(HARMLESS.sub('', line)) and not line.startswith('UI script:')]
        for line in faults[:10]:
            print('!', line[:240])
        # (a film has numbers in its names; the editor puts a sheet of its thumbnails beside its picture)
        pictures = sorted(p for p in shots.iterdir() if re.fullmatch(r'shot[-_.]?\d+' if args.film else 'shot', p.stem))
        target = out/f'{args.name}.png'
        target.unlink(missing_ok=True) # (never an old picture for a new one)
        if args.film and pictures:
            contact_sheet(pictures[::args.film[1]][:args.film[2]], target)
        elif pictures:
            with Image.open(pictures[-1]) as image:
                image.convert('RGB').save(target)
        print(f'{"ok  " if code == 0 and target.is_file() else "FAIL"} exit {code}, {time.monotonic() - start:.0f} s: {target if target.is_file() else log}')
        return 0 if code == 0 and target.is_file() else 1


def free_port():
    """One of the ports the developers have (CLAUDE.md), that no server uses."""
    for port in range(8191, 8171, -1):
        with socket.socket(socket.AF_INET6, socket.SOCK_DGRAM) as probe:
            try:
                probe.bind(('::', port))
                return port
            except OSError:
                pass
    sys.exit('No free port from 8172 to 8191')


def online(args, project, out, label):
    from PIL import Image
    build, port = release(), free_port()
    with tempfile.TemporaryDirectory(prefix='b3d-online-', ignore_cleanup_errors=True) as folder:
        work = Path(folder).resolve()
        logs = {name: out/f'{args.name}-{name}.log' for name in ('server', '1', '2')}

        def start(name, command): # each in data folders of its own, as on three computers
            data = work/name
            shutil.copytree(project, data/'best3dgame/projects'/label, ignore=shutil.ignore_patterns(*IGNORED))
            env = dict(os.environ, XDG_DATA_HOME=str(data), XDG_CONFIG_HOME=str(data/'config'), LOCALAPPDATA=str(data))
            with logs[name].open('wb') as stream:
                return subprocess.Popen(command, cwd=ROOT, env=env, stdout=stream, stderr=subprocess.STDOUT)

        def player(name, steps):
            waits = sum(map(int, re.findall(r'\bwait (\d+)', steps)))
            return start(name, [build/('best3dgame'+EXE), '--hidden', '--lang', 'en', '--test-size', '1280', '720', '--connect', f'127.0.0.1:{port}',
                                '--realtime', '--frames', str(args.frames + waits), '--screenshot', work/f'{name}.bmp', *(['--ui', steps] if steps else [])])
        begun = time.monotonic()
        running = [start('server', [build/('best3dgame_server'+EXE), '--world', work/'world', '--project', label, '--port', str(port),
                                    *(args.flags.split() if args.flags else [])])]
        codes = []
        try:
            while 'running on UDP' not in logs['server'].read_text(encoding='utf-8', errors='replace'):
                if running[0].poll() is not None or time.monotonic() - begun > 20:
                    print('FAIL the server does not start:', logs['server'])
                    return 1
                time.sleep(0.1)
            running.append(player('1', args.ui or ''))
            time.sleep(args.later)
            running.append(player('2', args.ui2 or ''))
            for process in running[1:]:
                codes.append(process.wait(timeout=max(1, args.timeout - (time.monotonic() - begun))))
        except subprocess.TimeoutExpired:
            codes.append(f'stopped after {args.timeout} s')
        finally:
            for process in running:
                if process.poll() is None:
                    process.send_signal(signal.SIGTERM) # (Windows ends it at once: its world is only a test)
                    process.wait(timeout=20)
        joined = 0
        for name, log in logs.items():
            text = log.read_text(encoding='utf-8', errors='replace')
            joined += len(re.findall(r' joined \[', text)) if name == 'server' else 0
            for line in dict.fromkeys(re.findall(r'^(?:\d+ frames,.*|Largest prediction correction.*)$', text, re.M)):
                print(f'{name}: {line}')
            for line in [line for line in dict.fromkeys(text.splitlines()) if FAULT.search(HARMLESS.sub('', line)) and not line.startswith('UI script:')][:8]:
                print(f'! {name}: {line[:240]}')
        pictures = []
        for name in ('1', '2'):
            if (work/f'{name}.bmp').is_file():
                pictures.append(out/f'{args.name}-{name}.png')
                with Image.open(work/f'{name}.bmp') as image:
                    image.convert('RGB').save(pictures[-1])
        good = codes == [0, 0] and joined == 2 and len(pictures) == 2
        print(f'{"ok  " if good else "FAIL"} {joined} players joined, exit {codes}, {time.monotonic() - begun:.0f} s:', *pictures or [logs['server']])
        return 0 if good else 1


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    tests = commands.add_parser('test', help='tests, the long ones only with --all')
    tests.add_argument('cases', nargs='*', help='only these cases of the C++ tests of the project')
    tests.add_argument('--all', action='store_true', help='everything, before a commit')
    tests.add_argument('--engine', action='store_true', help='the tests of the engine too')
    shot = commands.add_parser('shot', help='a picture of the game')
    shot.add_argument('--ui', help='steps of a UI script (docs/testing/game.md)')
    shot.add_argument('--size', type=int, nargs=2, default=(1280, 720))
    shot.add_argument('--random', type=int, default=3, help='seed of what is rolled')
    shot.add_argument('--film', type=int, nargs=3, metavar=('FIRST', 'EVERY', 'COUNT'), help='a sheet of COUNT pictures from frame FIRST on')
    shot.add_argument('--title', action='store_true', help='stay at the title of the project')
    editor = commands.add_parser('editor', help='a picture of the editor')
    editor.add_argument('--script', help='steps of an editor script (docs/testing/editor.md)')
    editor.set_defaults(film=None)
    pair = commands.add_parser('online', help='a dedicated server with two players')
    pair.add_argument('name', help='name of the pictures')
    pair.add_argument('--ui', help='steps of the first player, who is the host of the lobby')
    pair.add_argument('--ui2', help='steps of the second one')
    pair.add_argument('--later', type=float, default=6, help='seconds after which the second one joins')
    pair.add_argument('--frames', type=int, default=500, help='pictures each player stays, besides the waits of the steps')
    pair.add_argument('--flags', help='further options of the server')
    pair.add_argument('--timeout', type=int, default=100, help='seconds')
    for command in (shot, editor):
        command.add_argument('name', help='name of the picture; a visual entry of tools/quality.json brings its steps')
        command.add_argument('--scene', help='begin in this scene of the project')
        command.add_argument('--frames', type=int)
        command.add_argument('--lang')
        command.add_argument('--debug', action='store_true', help='the Debug build with its Vulkan validation')
        command.add_argument('--flags', help='further options of the program')
        command.add_argument('--timeout', type=int, default=100, help='seconds')
    for command in (tests, shot, editor, pair):
        command.add_argument('--project', type=Path)
    args = parser.parse_args()
    quality.own_python()
    project = args.project.resolve() if args.project else Path.cwd() if Path('project.txt').is_file() else None
    if project and not (project/'project.txt').is_file():
        parser.error('Expected a project directory containing project.txt')
    label = 'engine'
    if project:
        named = re.search(r'^name "([^"]+)"', (project/'project.txt').read_text(encoding='utf-8'), re.M)
        label = named[1] if named else project.name
    if args.command != 'test' and not re.fullmatch(r'[\w-]+', args.name):
        parser.error('The name of a picture has letters, digits, - and _')
    # (a further working copy of the same project has a folder of its own: two of them may be tested at the same time)
    copy = f'-{project.name}' if project and (project/'.git').is_file() else ''
    out = ROOT/'build/dev'/(label + copy)
    out.mkdir(parents=True, exist_ok=True)
    if args.command == 'online':
        if not project:
            parser.error('A server needs a project')
        return online(args, project, out, label)
    if args.command != 'test':
        return picture(args, project, out, label)
    if args.cases and args.all:
        parser.error('Either single cases or --all')
    with Turn(out/'test.lock'):
        return test(args, project, out)


if __name__ == '__main__':
    sys.exit(main())
