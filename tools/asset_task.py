"""Run a scoped graphics brief from Claude Code through the local Codex CLI."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dry-run', action='store_true', help='Verify model and executable without contacting a service')
    parser.add_argument('--image', type=Path, action='append', default=[])
    args = parser.parse_args()
    role = tomllib.loads((ROOT/'.codex/agents/asset_builder.toml').read_text(encoding='utf-8'))
    codex = shutil.which('codex')
    if not codex or role['model'] != 'gpt-6.3-astra':
        parser.error('Graphics require Codex CLI and gpt-6.3-astra. No fallback model.')
    cmd = [codex, 'exec', '--ephemeral', '--no-subagents', '--sandbox', 'workspace-write',
           '--model', role['model'], '-c', 'model_reasoning_effort="'+role['model_reasoning_effort']+'"']
    for path in args.image:
        if not path.is_file():
            parser.error(f'Missing image: {path}')
        cmd.extend(['--image', str(path.resolve())])
    if args.dry_run:
        print(cmd)
        return 0
    brief = sys.stdin.read().strip()
    if not brief:
        parser.error('Pass a scoped asset brief on standard input')
    prompt = ('You are the assigned asset_builder subagent. Work directly in this checkout. '
              'Do not invoke this bridge again.\n'+role['developer_instructions']+'\nAssignment:\n'+brief)
    return subprocess.run([*cmd, '-'], cwd=ROOT, input=prompt.encode('utf-8'), check=False).returncode


if __name__ == '__main__':
    sys.exit(main())
