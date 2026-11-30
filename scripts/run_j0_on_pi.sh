#!/usr/bin/env bash
# J0 on the Raspberry Pi 5: platform report, then division latency as a
# function of the operands, with two independent timers (perf cycle counter
# and the 54 MHz generic timer) and, if the CPU has it, with DIT on and off.
#
#   bash scripts/run_j0_on_pi.sh --quick   # about 1 minute, checks the setup
#   bash scripts/run_j0_on_pi.sh           # the real run, a few minutes
#
# What it changes on the system, only until the next reboot, and puts back
# at the end: the CPU governor (performance) and, if perf is locked,
# kernel.perf_event_paranoid (set to 2 so a process can count its own
# cycles in user space). It asks before doing either.

set -euo pipefail
cd "$(dirname "$0")/.."

quick=0
[[ "${1:-}" == "--quick" ]] && quick=1
CPU=3                                    # the core the measurements are pinned to
stamp="$(date -u +%Y%m%d_%H%M%S)"
if (( quick )); then out="results/pi-quick/j0"; else out="results/pi/j0"; fi
mkdir -p "$out"

[[ "$(uname -m)" == "aarch64" ]] || { echo "this script is meant for the Pi (aarch64), not $(uname -m)"; exit 1; }
command -v gcc  >/dev/null || { echo "gcc missing: sudo apt install -y build-essential"; exit 1; }
command -v make >/dev/null || { echo "make missing: sudo apt install -y build-essential"; exit 1; }

# --- 1. read-only report --------------------------------------------------
bash scripts/pi_check.sh "$out/platform.txt"

# --- 2. system settings, with consent, restored on exit -------------------
paranoid_before="$(cat /proc/sys/kernel/perf_event_paranoid 2>/dev/null || echo na)"
gov_file="/sys/devices/system/cpu/cpu$CPU/cpufreq/scaling_governor"
gov_before="$(cat "$gov_file" 2>/dev/null || echo na)"

restore() {
    if [[ "$paranoid_before" != "na" && "$(cat /proc/sys/kernel/perf_event_paranoid)" != "$paranoid_before" ]]; then
        sudo sysctl -q -w kernel.perf_event_paranoid="$paranoid_before" || true
    fi
    if [[ "$gov_before" != "na" ]]; then
        for g in /sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_governor; do
            echo "$gov_before" | sudo tee "$g" >/dev/null || true
        done
    fi
    echo "system settings restored (governor=$gov_before, perf_event_paranoid=$paranoid_before)"
}

echo
echo "Before measuring, this script will, until the next reboot:"
echo "  - set the CPU governor to 'performance' (now: $gov_before)"
if [[ "$paranoid_before" != "na" && "$paranoid_before" -gt 2 ]]; then
    echo "  - set kernel.perf_event_paranoid to 2 (now: $paranoid_before) so the benchmark can read its own cycle count"
fi
echo "Both are put back when the script ends."
read -r -p "Continue? [y/N] " answer
[[ "$answer" == "y" || "$answer" == "Y" ]] || { echo "nothing changed"; exit 0; }
trap restore EXIT

if [[ "$gov_before" != "na" ]]; then
    for g in /sys/devices/system/cpu/cpu[0-9]*/cpufreq/scaling_governor; do
        echo performance | sudo tee "$g" >/dev/null
    done
fi
if [[ "$paranoid_before" != "na" && "$paranoid_before" -gt 2 ]]; then
    sudo sysctl -q -w kernel.perf_event_paranoid=2
fi

# --- 3. build, disassembly, self-test --------------------------------------
make -s -C bench clean
make -s -C bench
make -s -C bench disasm
cp build/bench/div_latency.disasm.txt "$out/"
bash scripts/check_chains.sh "$out/div_latency.disasm.txt" | tee "$out/chains_check.txt"
./build/bench/div_latency --self-test | tee "$out/self_test.txt"
./build/bench/div_latency --dit-probe | tee "$out/dit_probe.txt"

# --- 4. measurements ------------------------------------------------------
env_log="$out/environment.csv"
echo "run,moment,utc,soc_temp_milli_c,cur_khz,throttled" > "$env_log"
snapshot() {   # snapshot RUN MOMENT
    local thr
    thr="$(vcgencmd get_throttled 2>/dev/null | cut -d= -f2 || true)"
    echo "$1,$2,$(date -u +%H:%M:%S),$(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null || echo na),$(cat "/sys/devices/system/cpu/cpu$CPU/cpufreq/scaling_cur_freq" 2>/dev/null || echo na),${thr:-na}" >> "$env_log"
}

common=(--cpu "$CPU")
(( quick )) && common+=(--smoke)

run() {   # run NAME EXTRA_ARGS...
    local name="$1"; shift
    echo "--- run $name"
    snapshot "$name" before
    taskset -c "$CPU" ./build/bench/div_latency "${common[@]}" "$@" --out "$out/div_latency_$name.csv"
    snapshot "$name" after
    grep '^# timer' "$out/div_latency_$name.csv"
}

run perf
run cntvct --fallback-timer
if grep -q '^dit_hwcap=1' "$out/dit_probe.txt"; then
    run perf_dit0 --dit 0
    run perf_dit1 --dit 1
else
    echo "no HWCAP_DIT on this CPU/kernel: DIT runs skipped" | tee "$out/dit_runs_skipped.txt"
fi

# --- 5. pack ----------------------------------------------------------------
if (( quick )); then
    echo "quick run done, results in $out (not kept)"
else
    tar czf "results_pi_j0_$stamp.tar.gz" "$out"
    echo "done: copy results_pi_j0_$stamp.tar.gz to the PC and unpack it at the repository root"
fi
