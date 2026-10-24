"""Compile isolated network tests with sanitizers and a smaller capacity profile."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
# Ask Make for its actual compiler/source list, then replace only output/flags.
dry = subprocess.check_output(["make", "-B", "-n", "tests/test_wifi_mqtt"], cwd=root, text=True)
command = shlex.split(next(line for line in reversed(dry.splitlines()) if "tests/test_wifi_mqtt.c" in line))
sources = [word for word in command if word.endswith(".c")]
flags = [command[0], "-Icomponents/sensor", "-Icomponents/sd", "-Iinclude", "-Icomponents/signal_source", "-Iplatforms/host", "-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic"]
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
with tempfile.TemporaryDirectory(prefix="nebula-network-check-") as directory:
    for name in ("test_wifi_mqtt", "test_radio_power", "checkpoint_restart"):
        binary = str(Path(directory) / name)
        selected = [source if source != "tests/test_wifi_mqtt.c" else f"tests/{name}.c" for source in sources]
        print(f"BUILD {name}: ASan/UBSan, leak detection disabled (host ptrace limitation)", flush=True)
        subprocess.run(flags + ["-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
                       + selected + ["-o", binary, "-lm"], cwd=root, check=True)
        if name == "checkpoint_restart":
            image = str(Path(directory) / "state.bin")
            for mode in ("save", "resume"):
                subprocess.run([binary, mode, image], cwd=root, env=env, check=True)
        else:
            subprocess.run([binary], cwd=root, env=env, check=True)
    print("BUILD separate NEBULA_MAX_NODES=4 profile", flush=True)
    binary = str(Path(directory) / "network_four")
    subprocess.run(flags + ["-O2", "-DNEBULA_MAX_NODES=4"] + sources + ["-o", binary, "-lm"], cwd=root, check=True)
    subprocess.run([binary], cwd=root, check=True)
print("PASS network/radio/persistence ASan/UBSan and independent capacity=4 build", flush=True)
