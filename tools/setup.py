"""Sets up what the Python tools need, in one step: python tools/setup.py [--project PATH ...]

Creates a Python environment of its own in build/venv (nothing is installed into the system) with the packages of
tools/requirements.txt here and in the given projects. tools/quality.py uses it by itself. Run generators with the
Python it prints. Running it again brings the packages up to date.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import venv

ROOT = Path(__file__).resolve().parents[1]
FOLDER = ROOT/'build'/'venv'
PYTHON = FOLDER/('Scripts/python.exe' if os.name == 'nt' else 'bin/python')


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--project', type=Path, nargs='+', default=[], help='Projects whose tools are used too')
    args = parser.parse_args()
    lists = [ROOT/'tools/requirements.txt']
    for project in args.project:
        if not (project/'project.txt').is_file():
            parser.error(f'{project} is no project (no project.txt)')
        if (project/'tools/requirements.txt').is_file():
            lists.append(project.resolve()/'tools/requirements.txt')
    if not PYTHON.is_file():
        venv.create(FOLDER, with_pip=True)
    command = [PYTHON, '-m', 'pip', 'install', '--quiet', '--disable-pip-version-check', '--upgrade']
    for path in lists:
        command += ['-r', path]
    subprocess.run(command, check=True)
    print('Python for the tools:', PYTHON)
    if os.name != 'nt':
        missing = [name for name in ('cmake', 'glslc', 'c++') if not shutil.which(name)]
        if missing:
            print('Still missing for the build:', ', '.join(missing), '- see the head of build.sh')
    return 0


if __name__ == '__main__':
    sys.exit(main())
