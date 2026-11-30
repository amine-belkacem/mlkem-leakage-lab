# Running the measurements on the Raspberry Pi 5

My setup: Raspberry Pi 5 (16 GB), active cooler, Kali Linux 64-bit, keyboard and screen, no SSH. The repository is private for now, so the code goes over on a USB stick.

## On the PC

```bash
git archive --format=tar.gz --prefix=mlkem-leakage-lab/ -o mlkem-leakage-lab.tar.gz HEAD
```

Copy `mlkem-leakage-lab.tar.gz` to the stick.

## On the Pi

```bash
sudo apt update && sudo apt install -y build-essential
cd ~ && tar xzf /media/$USER/<stick>/mlkem-leakage-lab.tar.gz
cd mlkem-leakage-lab
bash scripts/run_j0_on_pi.sh --quick    # about a minute: checks the setup, numbers not kept
bash scripts/run_j0_on_pi.sh            # the real J0 run, a few minutes
```

Close the browser and anything else that uses the CPU before the real run, and leave the Pi alone while it runs. The script:

1. writes a read-only platform report (`platform.txt`): CPU features (is `dit` there?), perf permissions, governor, clocks, kernel command line, temperature, throttling, compiler versions;
2. tells you what it is about to change and asks first: the governor goes to `performance`, and `kernel.perf_event_paranoid` goes to 2 if it is higher (otherwise a process cannot count its own cycles). Both go back to their old values when the script ends, and neither survives a reboot anyway;
3. builds `div_latency` with `-O2 -mcpu=cortex-a76`, saves the disassembly of the chains, runs the self-test (8 quotients computed by hand) and the DIT probe;
4. measures the division latency pinned on core 3, twice: once with the cycle counter, once with the 54 MHz generic timer, so the two sources can be checked against each other. If the CPU reports DIT, two more runs with DIT off and on;
5. logs the temperature, the clock and the throttling flags before and after each run;
6. packs everything into `results_pi_j0_<date>.tar.gz`.

That archive comes back to the PC on the stick and gets unpacked at the repository root. Then:

```bash
python analysis/report_j0.py results/pi/j0 --figures figures
```

## If something goes wrong

- `perf_event_open failed: Permission denied` in the CSV header (`why_not_perf`): the paranoid setting was not lowered. The run still works on the generic timer, but at 54 MHz one tick is about 44 core cycles, so only long chains say anything.
- `ECHEC self-test ...`: the assembly computes a wrong quotient. Nothing is measured in that case; send me the line.
- `--dit asked but this CPU/kernel does not report HWCAP_DIT`: should not happen, the script only asks for DIT when the probe found it.
