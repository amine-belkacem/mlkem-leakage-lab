#!/usr/bin/env bash
# Collects what J0 needs to know about the Pi before any timing is trusted:
# CPU model and features (is DIT there?), perf permissions, governor and
# clocks, kernel command line (isolated cores?), temperature, throttling,
# compilers. Read-only: it changes nothing on the system.
#
# usage: bash scripts/pi_check.sh OUT_FILE

set -euo pipefail
out="${1:?usage: pi_check.sh OUT_FILE}"
mkdir -p "$(dirname "$out")"

show() {   # show TITLE COMMAND...: never stops the script if a tool is missing
    local title="$1"; shift
    echo "== $title"
    "$@" 2>&1 || echo "(not available)"
    echo
}

read_file() { cat "$1" 2>/dev/null || echo "na"; }

{
    show "date (UTC)" date -u +%Y-%m-%dT%H:%M:%SZ
    echo "== board"
    tr -d '\0' < /proc/device-tree/model 2>/dev/null || echo "(not available)"
    echo
    echo
    show "kernel" uname -a
    show "os" grep -E '^(PRETTY_NAME|VERSION_ID)=' /etc/os-release
    show "lscpu" lscpu
    echo "== /proc/cpuinfo (cpu 0)"
    awk 'BEGIN{RS=""} NR==1' /proc/cpuinfo
    echo
    echo "== features of interest"
    features="$(grep -m1 -E '^Features' /proc/cpuinfo | cut -d: -f2 || true)"
    for f in dit sb ssbs flagm paca pacg; do
        if grep -qw "$f" <<< "$features"; then echo "$f=yes"; else echo "$f=no"; fi
    done
    echo
    echo "== perf permissions"
    echo "perf_event_paranoid=$(read_file /proc/sys/kernel/perf_event_paranoid)"
    echo "perf_user_access=$(read_file /proc/sys/kernel/perf_user_access)"
    echo
    show "kernel command line" cat /proc/cmdline
    echo "== cpufreq"
    for c in /sys/devices/system/cpu/cpu[0-9]*; do
        n="$(basename "$c")"
        echo "$n governor=$(read_file "$c/cpufreq/scaling_governor")" \
             "cur_khz=$(read_file "$c/cpufreq/scaling_cur_freq")" \
             "min_khz=$(read_file "$c/cpufreq/scaling_min_freq")" \
             "max_khz=$(read_file "$c/cpufreq/scaling_max_freq")"
    done
    echo
    echo "== thermal"
    echo "soc_temp_milli_c=$(read_file /sys/class/thermal/thermal_zone0/temp)"
    show "throttling (vcgencmd)" vcgencmd get_throttled
    show "gcc" gcc --version
    show "clang" clang --version
    show "valgrind" valgrind --version
    show "objdump" objdump --version
} > "$out"

echo "platform report written to $out"
