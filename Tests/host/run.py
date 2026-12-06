"""Build fresh sanitizer binaries from actual firmware sources with HAL/RTOS stubs."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
TESTS = ROOT / "Tests/host"
BUILD = ROOT / "build/host-tests"
BUILD.mkdir(parents=True, exist_ok=True)
stage = Path(tempfile.mkdtemp(prefix="p1-", dir=BUILD))
compiler = os.environ.get("CXX", "/usr/bin/g++")

for stub in (TESTS / "stubs").glob("*.h"):
    shutil.copy(stub, stage)
for path in ["Application/Little-C.cpp", "Application/Little-C.h",
             "Application/GrblComm.cpp", "Application/GrblComm.h",
             "Application/FramedUart.cpp", "Application/FramedUart.h",
             "DevCore/Framework/Result.h", "DevCore/Interfaces/IUart.h",
             "DevCore/Math/Decimal32.h", "Application/Version.h"]:
    text = (ROOT / path).read_text()
    # Expose state to fault injection only in the isolated host build.
    if path.endswith("GrblComm.h"):
        text = text.replace("private:", "public:")
    (stage / Path(path).name).write_text(text)

flags = [compiler, "-std=c++17", "-g", "-O1", "-fno-omit-frame-pointer",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-Wno-register", "-Wno-format",
         "-I", str(stage)]
sources = [str(stage / name) for name in ["Little-C.cpp", "GrblComm.cpp", "FramedUart.cpp"]]
# Compile the complete streaming timer against minimal UI/SD doubles; no
# streaming decisions are reimplemented in the harness.
sender = (ROOT / "Application/ProgramSender.cpp").read_text()
timer = sender[sender.index("Result ProgramSender::TimerExpired("):
               sender.index("Result ProgramSender::ProcessSpeedFeed(")]
(stage / "sender_timer.cpp").write_text('#include "sender.h"\n' + timer)
shutil.copy(TESTS / "sender.h", stage)
binary = stage / "regression"
subprocess.run(flags + sources + [str(stage / "sender_timer.cpp"), str(TESTS / "regression.cpp"),
                                  "-o", str(binary)], check=True)
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="halt_on_error=1")
subprocess.run([str(binary)], check=True, timeout=120, env=dict(env, SCRIPTS_DIR=str(ROOT / "Scripts")))

# Settings storage: the real NVM.cpp over a simulated EEPROM with power loss
# and bus error injection. Own stage and own doubles: stubs/NVM.h used above
# replaces the class this test is about. NVM_SEED and NVM_SEEDS set the first
# seed and the number of seeds of the random part.
nvm_stage = stage / "nvm"
nvm_stage.mkdir()
for stub in (TESTS / "stubs_nvm").glob("*.h"):
    shutil.copy(stub, nvm_stage)
for path in ["Application/NVM.cpp", "Application/NVM.h", "Application/Version.h",
             "DevCore/Framework/Result.h", "DevCore/Math/Crc32.cpp", "DevCore/Math/Crc32.h"]:
    text = (ROOT / path).read_text()
    # The test resets NVM::data[] at every simulated power on
    if path.endswith("NVM.h"):
        text = text.replace("private:", "public:")
    (nvm_stage / Path(path).name).write_text(text)
nvm_binary = nvm_stage / "nvm"
subprocess.run(flags[:-2] + ["-I", str(nvm_stage), str(nvm_stage / "NVM.cpp"), str(nvm_stage / "Crc32.cpp"),
                             str(TESTS / "nvm.cpp"), "-o", str(nvm_binary)], check=True)
subprocess.run([str(nvm_binary), os.environ.get("NVM_SEED", "1"), os.environ.get("NVM_SEEDS", "3000")],
               check=True, timeout=600, env=env)

# USB CDC interface: the real UsbCdcUart.cpp over a simulated CDC class driver
# and host. Own stage and doubles(stubs_usb/), like the settings storage test.
usb_stage = stage / "usb"
usb_stage.mkdir()
for stub in (TESTS / "stubs_usb").glob("*.h"):
    shutil.copy(stub, usb_stage)
for path in ["Application/UsbCdcUart.cpp", "Application/UsbCdcUart.h",
             "DevCore/Framework/Result.h", "DevCore/Interfaces/IUart.h"]:
    shutil.copy(ROOT / path, usb_stage)
usb_binary = usb_stage / "usb_cdc_uart"
subprocess.run(flags[:-2] + ["-I", str(usb_stage), str(usb_stage / "UsbCdcUart.cpp"),
                             str(TESTS / "usb_cdc_uart.cpp"), "-o", str(usb_binary)], check=True)
subprocess.run([str(usb_binary)], check=True, timeout=60, env=env)

# The interpreter alone: standard headers only, no warnings with GCC and Clang
# in C++14, with 16 and 32 bit addresses and without the execution budget.
for cxx in ["g++", "clang++"]:
    if shutil.which(cxx) is None:
        print(f"{cxx} not found, standalone build skipped", flush=True)
        continue
    for defines in [[], ["-DLITTLEC_ADDR_TYPE=uint32_t", "-DLITTLEC_EXECUTION_BUDGET=0"]]:
        subprocess.run([cxx, "-std=c++14", "-Wall", "-Wextra", "-Werror", "-c"] + defines +
                       [str(ROOT / "Application/Little-C.cpp"), "-o", str(stage / "standalone.o")], check=True)
print("Interpreter builds alone without warnings", flush=True)

# Compare stock script output with the interpreter of BASELINE_REF. The pendant
# functions are host functions now: the part of GCodeGeneratorScr.cpp with
# them(and the menu parser) is compiled for the current interpreter only.
gen = (ROOT / "Application/GCodeGeneratorScr.cpp").read_text()
part = gen[gen.index("bool GCodeGeneratorScr::GetGlobalVariableCommentString("):
           gen.index("// ***   Private constructor")]
shutil.copy(TESTS / "menu.h", stage)
(stage / "host.cpp").write_text('#include "menu.h"\n' + part[:part.rindex("// ****")] +
    "void RegisterHostFunctions(LittleC& interpreter) {\n"
    "  interpreter.SetHostFunctions(GCodeGeneratorScr::HOST_FUNCTIONS, GCodeGeneratorScr::HOST_FUNCTIONS_CNT, nullptr);\n}\n")
baseline_ref = os.environ.get("BASELINE_REF", "HEAD")
baseline = stage / "baseline"
baseline.mkdir()
for name in ["Little-C.cpp", "Little-C.h"]:
    content = subprocess.check_output(["git", "show", f"{baseline_ref}:Application/{name}"], cwd=ROOT)
    (baseline / name).write_bytes(content)
# Scripts use fp1()...fp9(); an interpreter without them gets them as wrappers
# of printfp() in front of the script(the scripts themselves can't have them:
# they would clash with the built-ins). print() runs printfp() while it goes
# through its arguments and skips the void result, so the output is the same.
wrapper = "".join("void fp%d(int x)\n{\n  printfp(x, %d);\n}\n" % (n, 10 ** n) for n in range(1, 10))
wrapped = stage / "wrapped"
wrapped.mkdir()
old_binary = baseline / "scripts"
new_binary = stage / "scripts"
common = [str(stage / "GrblComm.cpp"), str(stage / "FramedUart.cpp"), str(TESTS / "scripts.cpp")]
subprocess.run(flags[:-2] + ["-I", str(baseline), "-I", str(stage), str(baseline / "Little-C.cpp")] + common
               + ["-o", str(old_binary)], check=True)
# Does the baseline have fp3()? Ask it.
probe = wrapped / "probe.c"
probe.write_text("main()\n{\n  print(fp3(1));\n}\n")
baseline_has_fp = subprocess.run([str(old_binary), str(probe)], capture_output=True, timeout=30, env=env).stdout == b"0.001"
subprocess.run(flags + [str(stage / "Little-C.cpp"), str(stage / "host.cpp")] + common + ["-o", str(new_binary)], check=True)
for script in sorted((ROOT / "Scripts").iterdir()):
    if script.suffix not in [".ms", ".ls"]:
        continue
    old_script = script
    if not baseline_has_fp:
        old_script = wrapped / script.name
        old_script.write_text(wrapper + script.read_text())
    # Only successful output is compared: line numbers of the wrapped script differ
    old = subprocess.check_output([str(old_binary), str(old_script)], timeout=30, env=env)
    new = subprocess.check_output([str(new_binary), str(script)], timeout=30, env=env)
    assert old == new, f"Generated output changed: {script.name}"
    print(f"Unchanged script output: {script.name} ({len(new)} bytes)", flush=True)
print("All P1 host checks passed", flush=True)
