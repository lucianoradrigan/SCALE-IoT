# Baseline

Executed `make -C /tmp/nebula-v02-baseline test` on a separate copy of v0.2 to avoid writing build products into the source input. Both `test_fw` and `test_config` passed with C11, -Wall -Wextra -Werror -pedantic -O2. Exact output: `results/baseline.log`.

These are host mocks, not measurements from a RISC-V core or FPGA. New test logs are separate. Python parity uses three synthetic 2048-sample vectors and `rtol=0.005, atol=0.00005`.
