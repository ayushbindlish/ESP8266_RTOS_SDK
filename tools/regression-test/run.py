#!/usr/bin/env python
"""
Build the regression tests, run them on a board, and report the result.

    python run.py [-p PORT] [--no-build] [--build-dir DIR] [--config "CONFIG_X=y" ...]

The Wi-Fi tests run when a network is given, either in the environment (SSID and PASS)
or in a file with the lines SSID=... and PASS=... (see --wifi).
"""
import argparse
import os
import re
import subprocess
import sys
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
IDF_PATH = os.environ.get('IDF_PATH') or os.path.abspath(os.path.join(HERE, '..', '..'))
BAUD = 74880


def build(build_dir, config):
    defaults = os.path.join(build_dir, 'sdkconfig.defaults')
    os.makedirs(build_dir, exist_ok=True)
    with open(os.path.join(HERE, 'sdkconfig.defaults')) as f:
        text = f.read() + '\n'.join(config) + '\n'
    if not os.path.exists(defaults) or open(defaults).read() != text:
        with open(defaults, 'w') as f:
            f.write(text)
        with open(os.path.join(build_dir, 'sdkconfig'), 'w') as f:  # must exist before the first build
            f.write(text)
    result = subprocess.run([sys.executable, os.path.join(IDF_PATH, 'tools', 'idf.py'), '-C', HERE, '-B', build_dir,
                             '-DSDKCONFIG=' + os.path.join(build_dir, 'sdkconfig'), '-DSDKCONFIG_DEFAULTS=' + defaults, 'build'],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
    if result.returncode != 0:
        lines = result.stdout.splitlines()
        errors = [line for line in lines if 'error' in line.lower() or 'undefined reference' in line]
        sys.exit('\n'.join((errors or lines)[-20:]) + '\nBuild failed')


def flash(build_dir, port):
    with open(os.path.join(build_dir, 'flash_project_args')) as f:
        args = f.read().split()
    esptool = os.path.join(IDF_PATH, 'components', 'esptool_py', 'esptool', 'esptool.py')
    subprocess.check_call([sys.executable, esptool, '-p', port, '-b', '460800', 'write_flash'] + args,
                          cwd=build_dir, stdout=subprocess.DEVNULL)


def read_wifi(path):
    values = dict(os.environ)
    if path and os.path.exists(path):
        with open(path) as f:
            values = dict(line.strip().split('=', 1) for line in f if '=' in line)
    return '{}\t{}\n'.format(values['SSID'], values['PASS']) if values.get('SSID') else '\n'


def monitor(port, wifi, only, timeout):
    device = serial.Serial(port, BAUD, timeout=0.1)
    device.dtr = False
    device.rts = True  # hold the board in reset
    time.sleep(0.1)
    device.reset_input_buffer()
    device.rts = False
    end = time.time() + timeout
    crashes = 0
    started = False
    data = b''
    while time.time() < end:
        data += device.read(256)
        while b'\n' in data:
            line, data = data.split(b'\n', 1)
            text = re.sub(r'\x1b\[[0-9;]*m', '', line.decode('latin-1')).strip()  # the Wi-Fi library prints colours
            if text == 'GROUPS?':
                if started:
                    print('CRASH the board restarted')
                    return False
                started = True
                time.sleep(0.1)
                device.write((','.join(only) + '\n').encode())
            elif text == 'WIFI?':
                time.sleep(0.1)
                device.write(wifi.encode())
            elif text.startswith(('no connection', 'read ', 'PASS', 'FAIL', 'SKIP', '==', 'mbedTLS', 'lowest')):
                print(text, flush=True)
            elif text.startswith('DONE'):
                print(text, flush=True)
                return text.endswith('failed=0')
            elif 'Guru Meditation' in text or 'abort()' in text or 'smashing' in text or 'PC   ' in text:
                print('CRASH', text)
                crashes += 'PC   ' not in text
            if crashes > 1:
                return False
    print('No result after {} seconds'.format(timeout))
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('-p', '--port', default='/dev/ttyUSB0')
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--no-run', action='store_true', help='only build')
    parser.add_argument('--build-dir', default=os.path.join(HERE, 'build'))
    parser.add_argument('--config', nargs='*', default=[], help='extra sdkconfig lines')
    parser.add_argument('--wifi', help='file with SSID=... and PASS=...')
    parser.add_argument('--only', nargs='*', default=[], metavar='GROUP', help='timers pins spi i2c system cxx net tls wifi')
    parser.add_argument('--timeout', type=int, default=150)
    args = parser.parse_args()
    build_dir = os.path.abspath(args.build_dir)

    if not args.no_build:
        build(build_dir, args.config)
    if args.no_run:
        return
    flash(build_dir, args.port)
    sys.exit(0 if monitor(args.port, read_wifi(args.wifi), args.only, args.timeout) else 1)


if __name__ == '__main__':
    main()
