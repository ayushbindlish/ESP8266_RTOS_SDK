#!/usr/bin/env python
"""Build the unit tests of the components, run them on a board and print the results.

All tests together do not fit in the flash memory that a program can use, so they are built in groups:

    python run.py                    all groups
    python run.py --group storage    one group
    python run.py --only "[nvs]"     tests with this text in their name or tags
"""
import argparse
import os
import re
import subprocess
import sys
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
IDF_PATH = os.path.realpath(os.path.join(HERE, '..', '..'))
BAUD = 74880

GROUPS = {
    'system': 'app_update esp8266 esp_event freertos heap log newlib nvs_flash pthread spi_flash',
    'storage': 'fatfs spiffs vfs wear_levelling',
    'network': 'esp_http_client esp_http_server mdns mqtt protocomm tcp_transport wpa_supplicant',
    'libsodium': 'libsodium',
}
# Tests with these tags need more hardware (an SD card, a second board), restart the board on purpose,
# or were switched off by their author
SKIP = ('[ignore]', '[test_env=', '[multi_device]', '[multi_stage]', '[reset=')


def build(group, folder):
    env = dict(os.environ, IDF_PATH=IDF_PATH)
    os.makedirs(folder, exist_ok=True)
    config = os.path.join(folder, 'sdkconfig')
    if not os.path.exists(config):
        with open(os.path.join(HERE, 'sdkconfig.defaults')) as f, open(config, 'w') as out:
            out.write(f.read())
    subprocess.check_call([sys.executable, os.path.join(IDF_PATH, 'tools', 'idf.py'), '-B', folder, '-DSDKCONFIG=' + config,
                           '-DTEST_COMPONENTS=' + GROUPS[group], 'build'], cwd=HERE, env=env)


def flash(folder, port):
    with open(os.path.join(folder, 'flash_project_args')) as f:
        args = f.read().split()
    esptool = os.path.join(IDF_PATH, 'components', 'esptool_py', 'esptool', 'esptool.py')
    subprocess.check_call([sys.executable, esptool, '-p', port, '-b', '460800', 'write_flash'] + args,
                          cwd=folder, stdout=subprocess.DEVNULL)


class Board:
    def __init__(self, port):
        self.serial = serial.Serial(port, BAUD, timeout=0.2)
        self.reset()

    def reset(self):
        self.serial.dtr = False
        self.serial.rts = True
        time.sleep(0.1)
        self.serial.rts = False
        self.read_until('Press ENTER', 10)

    def read_until(self, pattern, timeout):
        """Return the text up to the pattern, and the match or None if it did not come in time."""
        text = ''
        end = time.time() + timeout
        while time.time() < end:
            text += self.serial.read(self.serial.in_waiting or 1).decode('latin-1')
            match = re.search(pattern, text)
            if match:
                return text, match
        return text, None

    def tests(self):
        self.serial.write(b'\n')
        text, _ = self.read_until('Enter test for running', 20)
        return re.findall(r'^\((\d+)\)\t"(.*)" (\[.*\])', text, re.M)

    def run(self, number, timeout):
        self.serial.write(('%s\n' % number).encode())
        text, match = self.read_until(r'(\d+) Tests (\d+) Failures (\d+) Ignored|Press ENTER', timeout)
        if match is None:
            self.reset()
            return 'HANG', text
        if match.group(1) is None:
            return 'CRASH', text
        self.read_until('Enter next test', 5)
        if match.group(2) != '0':
            self.reset()  # a failed test can keep memory or the serial port
        return ('FAIL' if match.group(2) != '0' else 'IGNORE' if match.group(3) != '0' else 'PASS'), text


def run(port, only, timeout, verbose):
    board = Board(port)
    results = []
    for number, name, tags in board.tests():
        if only and not any(text in name + ' ' + tags for text in only):
            continue
        if any(tag in tags for tag in SKIP):
            result = 'SKIP'
        else:
            result, text = board.run(number, timeout)
            if verbose or result in ('FAIL', 'CRASH', 'HANG'):
                print('\n'.join('    ' + line for line in text.splitlines()[-25:]))
        print(result, name, tags, flush=True)
        results.append(result)
    board.serial.close()
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('-p', '--port', default='/dev/ttyUSB0')
    parser.add_argument('--group', nargs='*', choices=sorted(GROUPS), default=sorted(GROUPS))
    parser.add_argument('--only', nargs='*', help='text that must be in the name or the tags of a test')
    parser.add_argument('--timeout', type=int, default=300, help='seconds for one test, some take minutes')
    parser.add_argument('--build-dir', default=os.path.join(HERE, 'builds'))
    parser.add_argument('--no-build', action='store_true')
    parser.add_argument('--no-run', action='store_true')
    parser.add_argument('-v', '--verbose', action='store_true', help='print the output of every test')
    args = parser.parse_args()

    results = []
    for group in args.group:
        folder = os.path.join(os.path.abspath(args.build_dir), group)
        if not args.no_build:
            build(group, folder)
        if not args.no_run:
            print('== ' + group, flush=True)
            flash(folder, args.port)
            results += run(args.port, args.only, args.timeout, args.verbose)
    if not args.no_run:
        print('DONE', ', '.join('%s %d' % (r, results.count(r)) for r in ('PASS', 'FAIL', 'CRASH', 'HANG', 'IGNORE', 'SKIP')))
        sys.exit(any(r in ('FAIL', 'CRASH', 'HANG') for r in results) or 'PASS' not in results)


if __name__ == '__main__':
    main()
