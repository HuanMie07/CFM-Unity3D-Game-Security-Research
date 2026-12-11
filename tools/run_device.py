import argparse
import hashlib
import math
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import sys
import time

project = Path(__file__).resolve().parent.parent
parser = argparse.ArgumentParser(
    description="Deploy and run the native ARM64 overlay. No driver installation or loading.",
    epilog="Environment: CFM_ADB (or ADB) selects the adb executable; ANDROID_SERIAL selects a device. "
           "--dry-run validates arguments and prints planned commands without invoking adb.")
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--demo', action='store_true', help='synthetic figures, no driver or game reads')
mode.add_argument('--inspect', action='store_true', help='read-only game memory, no gyro')
mode.add_argument('--live', action='store_true', help='game memory through the driver selected in the terminal (default mode)')
parser.add_argument('--serial', default=os.environ.get('ANDROID_SERIAL'), help='adb device serial')
parser.add_argument('--adb', default=os.environ.get('CFM_ADB', os.environ.get('ADB', 'adb')),
                    help='adb executable path (may contain spaces)')
parser.add_argument('--pid', type=int, help='optional PID; must match the current game process')
parser.add_argument('--aim', choices=['off', 'head', 'chest', 'abdomen', 'nearest'], default=None)
parser.add_argument('--trigger', choices=['always', 'fire', 'scope', 'scope-or-fire'], default=None)
parser.add_argument('--priority', choices=['crosshair', 'distance'], default=None)
parser.add_argument('--fps', '--frame-rate', dest='fps', type=int, default=None,
                    help='render target, 30..240 or 0 for device maximum; omitted restores saved setting')
parser.add_argument('--seconds', type=float, default=None, help='duration; 0 means until interrupted')
parser.add_argument('--radius', type=float, default=None)
parser.add_argument('--max-distance', type=float, default=None)
parser.add_argument('--speed', type=float, default=None)
parser.add_argument('--sensitivity', type=int, default=None)
parser.add_argument('--multiplier', type=float, default=None)
parser.add_argument('--no-skeleton', action='store_true')
parser.add_argument('--no-boxes', action='store_true')
parser.add_argument('--no-top-lines', action='store_true')
parser.add_argument('--no-health', action='store_true')
parser.add_argument('--no-armor', action='store_true')
parser.add_argument('--no-names', action='store_true')
parser.add_argument('--no-distances', action='store_true')
parser.add_argument('--no-count', action='store_true')
parser.add_argument('--free-for-all', action='store_true', help='draw all other living players')
parser.add_argument('--menu', action='store_true', help='start with the drawing menu expanded')
parser.add_argument('--show-radius', action='store_true', help='show the aim radius circle')
parser.add_argument('--cover-check', action='store_true', help='prefer selected exposed part using PhysX geometry')
parser.add_argument('--dry-run', action='store_true')
args = parser.parse_args()
if not args.demo and not args.inspect:
    args.live = True

if args.aim is not None and args.aim != 'off' and not args.live:
    parser.error('--aim head/chest/abdomen/nearest requires --live')
if args.cover_check and args.demo:
    parser.error('--cover-check requires game memory')
if args.fps is not None and args.fps != 0 and not 30 <= args.fps <= 240:
    parser.error('--fps must be 0 (automatic) or an integer from 30 to 240')
if args.pid is not None and not 0 < args.pid <= 2147483647:
    parser.error('--pid must be a positive 32-bit integer')
if args.pid is not None and args.demo:
    parser.error('--pid is not used in --demo')
if args.serial and (not re.fullmatch(r'[A-Za-z0-9_.:\-]+', args.serial)):
    parser.error('--serial contains invalid characters')
for name, low, high, inclusive in [
    ('seconds', 0, None, True), ('radius', 0, 10000, False),
    ('max_distance', 0, 100000, False), ('speed', 0, 1000, False),
    ('sensitivity', 1, 10000, True), ('multiplier', 0, 10, True)]:
    value = getattr(args, name)
    if value is None:
        continue
    if not math.isfinite(value) or (value < low if inclusive else value <= low) or (high is not None and value > high):
        parser.error('--' + name.replace('_', '-') + ' is outside the supported range')

PACKAGE = 'com.tencent.tmgp.cf'
REMOTE_DIR = '/data/local/tmp/cfm_native_overlay'
OVERLAY = project / 'bin' / 'cfm_overlay'
BENCHMARK = project / 'bin' / 'reader_benchmark'

def display(argv):
    print('+ ' + shlex.join([str(part) for part in argv]), flush=True)

def command(argv, capture=False, check=True, read_input=False):
    display(argv)
    return subprocess.run([str(part) for part in argv], capture_output=capture,
                          text=True, check=check,
                          stdin=None if read_input else subprocess.DEVNULL)

def android_shell(adb, argv, root=False, capture=False, check=True, interactive=False):
    line = shlex.join([str(part) for part in argv])
    if root:
        line = 'su -c ' + shlex.quote(line)
    shell_options = ['shell']
    if interactive and sys.stdin.isatty():
        shell_options.append('-t')
    elif not interactive:
        shell_options.append('-n')
    return command(adb + shell_options + [line], capture=capture, check=check,
                   read_input=interactive)

def arm64_elf(path):
    if not path.is_file():
        raise RuntimeError('Missing executable: ' + str(path) + '; build/copy the project bin files first')
    with path.open('rb') as file:
        header = file.read(64)
    if len(header) != 64 or header[:7] != b'\x7fELF\x02\x01\x01' or struct.unpack_from('<H', header, 18)[0] != 183:
        raise RuntimeError('Not an ARM64 little-endian ELF64 executable: ' + str(path))
    if struct.unpack_from('<H', header, 16)[0] not in (2, 3):
        raise RuntimeError('ELF is not ET_EXEC/ET_DYN: ' + str(path))

def options(pid, effective_fps=None):
    selected = '--demo' if args.demo else '--live' if args.live else '--inspect'
    argv = [REMOTE_DIR + '/cfm_overlay', selected]
    if not args.demo:
        argv += ['--pid', str(pid)]
    # Omitted options keep the configuration restored by the executable.
    for name in ['aim', 'trigger', 'priority']:
        value = getattr(args, name)
        if value is not None:
            argv += ['--' + name, value]
    if effective_fps is not None:
        argv += ['--fps', str(effective_fps)]
    for name in ['seconds', 'radius', 'max_distance', 'speed', 'sensitivity', 'multiplier']:
        value = getattr(args, name)
        if value is not None:
            argv += ['--' + name.replace('_', '-'), str(value)]
    for name in ['no_skeleton', 'no_boxes', 'no_top_lines', 'no_health', 'no_armor',
                 'no_names', 'no_distances', 'no_count', 'free_for_all', 'menu', 'show_radius', 'cover_check']:
        if getattr(args, name):
            argv.append('--' + name.replace('_', '-'))
    return argv

def stage_executable(adb, source):
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    target = REMOTE_DIR + '/.' + source.name + '.' + digest[:16] + '.pending'
    command(adb + ['push', str(source), target])
    result = android_shell(adb, ['sha256sum', target], root=True, capture=True)
    values = result.stdout.strip().split()
    if not values or values[0] != digest:
        raise RuntimeError('Deployed SHA256 does not match: ' + source.name)
    android_shell(adb, ['chmod', '755', target], root=True)
    return target

def stop_owned_overlay(adb):
    """Allow only this project's executable to stop normally and zero gyro."""
    expected = REMOTE_DIR + '/cfm_overlay'
    def executable(pid):
        result = android_shell(adb, ['readlink', '/proc/' + str(pid) + '/exe'],
                               root=True, capture=True, check=False)
        return result.stdout.strip() if result.returncode == 0 else ''
    def owned(path):
        return path in (expected, expected + ' (deleted)')
    result = android_shell(adb, ['pidof', 'cfm_overlay'], root=True, capture=True, check=False)
    for value in result.stdout.split():
        if not value.isdecimal():
            raise RuntimeError('Unexpected overlay PID response')
        pid = int(value)
        if not owned(executable(pid)):
            continue
        android_shell(adb, ['kill', '-TERM', str(pid)], root=True)
        # Give normal shutdown enough time to release the gyro.
        deadline = time.monotonic() + 20
        while owned(executable(pid)):
            if time.monotonic() >= deadline:
                raise RuntimeError('Previous overlay has not exited; executable was not replaced')
            time.sleep(0.1)

try:
    if args.dry_run:
        serial = args.serial or 'SELECTED_DEVICE'
        adb = [args.adb, '-s', serial]
        print('DRY RUN: no process, device, file, or driver changes are performed.')
        display([args.adb, 'devices'])
        if not args.demo:
            display(adb + ['shell', shlex.join(['pidof', PACKAGE])])
        display(adb + ['shell', shlex.join(['mkdir', '-p', REMOTE_DIR])])
        pending_overlay = REMOTE_DIR + '/.cfm_overlay.SHA256.pending'
        pending_benchmark = REMOTE_DIR + '/.reader_benchmark.SHA256.pending'
        display(adb + ['push', str(OVERLAY), pending_overlay])
        display(adb + ['push', str(BENCHMARK), pending_benchmark])
        print('# Verify both SHA256 digests and chmod 755 before stopping this project.')
        pid = args.pid if args.pid is not None else 'CURRENT_PID'
        if not args.demo:
            print('# Recheck that PID is unchanged after deployment.')
            display(adb + ['shell', shlex.join(['pidof', PACKAGE])])
        print('# Send SIGTERM only to cfm_overlay whose /proc/PID/exe matches this project; wait for exit.')
        display(adb + ['shell', 'su -c ' + shlex.quote(shlex.join(['mv', '-f', pending_overlay, REMOTE_DIR + '/cfm_overlay']))])
        display(adb + ['shell', 'su -c ' + shlex.quote(shlex.join(['mv', '-f', pending_benchmark, REMOTE_DIR + '/reader_benchmark']))])
        # The executable restores saved settings; an explicit FPS overrides them.
        display(adb + ['shell', 'su -c ' + shlex.quote(shlex.join(options(pid, args.fps)))])
        sys.exit(0)

    arm64_elf(OVERLAY)
    arm64_elf(BENCHMARK)
    inventory = command([args.adb, 'devices'], capture=True)
    records = []
    for line in inventory.stdout.splitlines()[1:]:
        fields = line.split()
        if len(fields) >= 2:
            records.append((fields[0], fields[1]))
    if args.serial:
        matches = [state for serial, state in records if serial == args.serial]
        if matches != ['device']:
            raise RuntimeError('Selected device is absent, unauthorized, or offline: ' + args.serial)
        serial = args.serial
    else:
        # Require exactly one connected record, including unauthorized/offline
        # devices, so the script cannot silently select an unintended device.
        if len(records) != 1 or records[0][1] != 'device':
            raise RuntimeError('Exactly one authorized device is required, or select --serial explicitly')
        serial = records[0][0]
    adb = [args.adb, '-s', serial]

    effective_fps = args.fps

    def current_pid():
        result = android_shell(adb, ['pidof', PACKAGE], capture=True, check=False)
        values = result.stdout.strip().split()
        if result.returncode or not values or any(not v.isdecimal() for v in values):
            raise RuntimeError('The game process is not running: ' + PACKAGE)
        pids = [int(v) for v in values]
        if args.pid is not None:
            if args.pid not in pids:
                raise RuntimeError('--pid does not match the current game process')
            return args.pid
        if len(pids) != 1:
            raise RuntimeError('Multiple game PIDs found; select --pid explicitly')
        return pids[0]

    pid = current_pid() if not args.demo else None
    android_shell(adb, ['mkdir', '-p', REMOTE_DIR])
    pending_overlay = stage_executable(adb, OVERLAY)
    pending_benchmark = stage_executable(adb, BENCHMARK)
    if not args.demo and current_pid() != pid:
        raise RuntimeError('The game restarted during deployment; run again for the new PID')
    stop_owned_overlay(adb)
    if not args.demo and current_pid() != pid:
        raise RuntimeError('The game restarted during overlay shutdown; run again for the new PID')
    android_shell(adb, ['mv', '-f', pending_overlay, REMOTE_DIR + '/cfm_overlay'], root=True)
    android_shell(adb, ['mv', '-f', pending_benchmark, REMOTE_DIR + '/reader_benchmark'], root=True)
    result = android_shell(adb, options(pid, effective_fps), root=True, check=False,
                           interactive=True)
    sys.exit(result.returncode)
except KeyboardInterrupt:
    print('\nInterrupted.', file=sys.stderr)
    sys.exit(130)
except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
    print('run_device: ' + str(error), file=sys.stderr)
    sys.exit(1)
