#!/usr/bin/env python
"""
Check that menuconfig options which were broken before still build. No board is needed.

    python options.py [NAME ...]
"""
import concurrent.futures
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
IDF_PATH = os.environ.get('IDF_PATH') or os.path.abspath(os.path.join(HERE, '..', '..'))
PROJECT = os.path.join(IDF_PATH, 'examples', 'get-started', 'hello_world')

OPTIONS = {
    'console_none': ['CONFIG_ESP_CONSOLE_UART_NONE=y'],
    'time_none': ['CONFIG_ESP8266_TIME_SYSCALL_USE_NONE=y'],
    'run_time_stats': ['CONFIG_FREERTOS_USE_TRACE_FACILITY=y', 'CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS=y',
                       'CONFIG_FREERTOS_RUN_TIME_STATS_USING_CPU_CLK=y'],
    'stack_check': ['CONFIG_COMPILER_STACK_CHECK_MODE_STRONG=y'],
    'napt_without_ipv6': ['CONFIG_LWIP_IPV6=n', 'CONFIG_LWIP_IP_FORWARD=y', 'CONFIG_LWIP_IPV4_NAPT=y'],
    'reent': ['CONFIG_FREERTOS_ENABLE_REENT=y'],
    'mbedtls2': ['CONFIG_MBEDTLS_V2=y'],
    'mbedtls3': ['CONFIG_MBEDTLS_V3=y'],
    'mbedtls3_tls13': ['CONFIG_MBEDTLS_V3=y', 'CONFIG_MBEDTLS_SSL_PROTO_TLS1_3=y'],
}


def build(name):
    folder = tempfile.mkdtemp(prefix='options_')
    try:
        project = os.path.join(folder, 'project')
        shutil.copytree(PROJECT, project, ignore=shutil.ignore_patterns('build', 'sdkconfig*'))
        with open(os.path.join(project, 'sdkconfig.defaults'), 'w') as f:
            f.write('\n'.join(OPTIONS[name]) + '\n')
        result = subprocess.run([sys.executable, os.path.join(IDF_PATH, 'tools', 'idf.py'), '-C', project, 'build'],
                                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, universal_newlines=True)
        with open(os.path.join(project, 'sdkconfig')) as f:
            config = f.read().splitlines()
        missing = [o for o in OPTIONS[name] if not o.endswith('=n') and o not in config]
        errors = [line for line in result.stdout.splitlines() if 'error:' in line or 'undefined reference' in line]
        return result.returncode == 0 and not missing, errors[:3] + ['not set: ' + o for o in missing]
    finally:
        shutil.rmtree(folder)


def main():
    names = sys.argv[1:] or list(OPTIONS)
    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        for name, (ok, errors) in zip(names, pool.map(build, names)):
            print('PASS' if ok else 'FAIL', name)
            for error in errors:
                print('    ' + error)
            failed += not ok
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
