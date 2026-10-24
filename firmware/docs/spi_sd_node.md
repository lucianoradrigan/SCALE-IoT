# Current coordinator integration

The coordinator can now route produced Data2/InferResult packets automatically
to a persistent SD ring with scheduled radio upload. Communication timing is
selectable through protobuf v2. See [store-and-forward](store_forward_coordinator.md).
The block profile below still defines the SPI hardware boundary; FAT/NDJSON and
physical electrical/expander integration remain pending.

# Private SPI SD interface per emulated node

## Implemented boundary

Each host node can now attach an independent SD backing image. The MCU executes
a portable C driver that exchanges actual command/data bytes over full-duplex
SPI mode 0, MSB first, with explicit chip select. The model is separate from the
driver, sensor regressor, BMI270 registers and I2C. SPI is not substituted by a
host file-write call. No FPGA deployment or physical card access is performed.

- `include/fw_sd_spi.h`, `components/mcu/storage/fw_sd_spi.c`: MCU protocol and bounded block API.
- `components/sd/sd_spi_model.h/.c`: byte-level card endpoint and fault injection.
- `platforms/host/sd_node.c`: attachment and coordinator sleep/wake integration.
- `include/fw_sd_record.h`, `components/mcu/storage/fw_sd_record.c`: optional single-sector records
  containing the exact final typed protobuf bytes produced by the MCU.

This is a block-device prototype, not the original FAT/NDJSON storage service.
Configured packet spooling and remote communication scheduling are now
implemented; raw all-sample capture still requires appropriate production rate
and storage throughput. SPI/card electrical settings are not remotely selected. Existing nodes without an attached card keep their previous path.

## Source audit and board mapping

The original `esp32/main/board_pinout.h` selects SPI3, 4 MHz maximum, MOSI GPIO21,
SCLK GPIO38 and MISO GPIO47. SD CS is FXL6408 IO0, I2C address 0x44; other SPI
peripherals are deselected through expander IO4/6/7. These are original board
assignments, not inferred pins on an arbitrary ESP32 development board.

The source mounts through `nebulaedge_microsd`, continues sensing if mounting
fails, and unmounts before deep sleep. `nebulaedge_sdstorage` decodes Data1/Data2
protobuf into NDJSON using cJSON and FAT-backed stdio. Its SDK/mount/format/heap
dependencies cannot be reused directly in the current portable block backend.
The original format-on-mount-failure behavior is not copied: this prototype
never automatically formats or overwrites a filesystem.

The portable `fw_spi_bus_t.select` callback permits a real board adapter to use
an I2C expander for CS. The present host callback directly models CS; FXL6408
registers, CS-over-I2C latency, GPIO routing and electrical edges are not modeled.
The SPI signal names are MOSI, MISO, SCLK and active-low CS. Physical flash uses
its separate flash controller and must not be confused with this external SPI3
peripheral.

## Protocol profile

Initialization uses 400 kHz, at least 80 clocks with CS deasserted, CMD0, CMD8,
CMD55/ACMD41, CMD58 and CMD59 enabling CRC. Successful initialization switches to
4 MHz, matching the source's conservative SD clock. CMD17 reads one 512-byte
sector; CMD24 writes one; CMD13 checks post-write status. MCU code checks R1,
R7/OCR, data tokens, CRC7 command bytes, CRC16 data and the write response.
Outputs are copied to callers only after a verified read.

Protocol references: [SD Association simplified specifications](https://www.sdcard.org/downloads/pls/)
and [Analog Devices AN-1443](https://www.analog.com/en/resources/app-notes/an-1443.html).
The supported subset is not a claim of full SD certification. It uses SDHC
block addressing; SDSC, SDIO, CSD/CID capacity discovery, multi-block commands,
card erase, DMA and native 4-bit SDMMC are not implemented. Sector count/backing
capacity is supplied by the test platform. Small test images are finite models
with SDHC wire semantics, not capacity-compliant physical SDHC cards.

The driver has bounded attempts: eight CMD0 attempts, 64 ACMD41 attempts,
16 response bytes and 4096 token/busy polling bytes. Physical initialization
needs time-based limits appropriate to real cards; this functional bound is not
a measured card timing distribution. The model's 64 busy bytes are synthetic,
not flash-programming latency. `bytes` and `budget_us` expose transferred bytes
and the clock-derived bus budget. Like the existing I2C budget, SPI budget does
not delay the global MCU/sensor scheduler; contention and actual acquisition
loss caused by blocking SPI must be modeled before timing fidelity claims.

Each card has independent presence, write-protect, read-CRC fault and stuck-busy
controls. Busy completion commits staged bytes; timeout reports failure even if
completion is later possible. Power removal aborts an unfinished modeled write.
Committed bytes survive model power cycles. Real flash torn-write behavior and
filesystem crash consistency are not represented by this all-or-nothing model.

## API example

The platform owns an image buffer of at least `sectors * 512` bytes for the
lifetime of the attachment. Fill it explicitly when a blank image is desired;
attachment preserves supplied bytes.

```c
static uint8_t node0_image[8 * FW_SD_SECTOR_BYTES];
memset(node0_image, 0xff, sizeof node0_image);
/* Last argument: 0 keeps SD powered during sleep; 1 emulates a power switch. */
fw_status_t status = fleet_sd_attach(&fleet, 0, node0_image, 8, 0);
if (status == FW_OK) {
    status = fw_sd_spi_write(&fleet.nodes[0].sd, 2, sector_bytes);
}
```

`fw_sd_record_store(sd, lba, sequence, time_us, payload, length)` optionally
stores one packet per caller-selected sector. It does not wrap, auto-append,
find free space or mount FAT. Use only an explicitly reserved raw region/image;
these sectors are not files visible on an ordinary PC filesystem. Records use
`NSD1` at bytes 0–3, little-endian sequence at 4–7, timestamp at 8–15, payload
length at 16–17, zero reserved bytes 18–19, payload at 20 and a little-endian
CRC16 over bytes 0–509 at 510–511. Maximum payload is 490 bytes. Storage CRC is
separate from the SPI transfer CRC. The reader validates the complete record
before changing outputs. The integration test stores actual MCU Data2 protobuf
from the sensor path and retrieves the identical bytes; Python does not rebuild
those readings.

## Coordinated sleep, recovery and energy

Before sensor suspension, `host_sd_prepare_sleep` waits for card readiness and
checks status. Busy/error failure enters FAULT instead of claiming successful
MCU deep sleep. Successful preparation deselects the card and marks the driver
uninitialized. With `power_cut_on_sleep=1`, the model then powers off; with zero,
it remains powered and idle, consistent with unmounting alone. A power switch
is an explicit optional hardware assumption, not a feature inferred from the
original CS pin. CS high does not imply zero card current.

No firmware SPI traffic occurs during sleep. Wake reinitializes an attached
card. Card initialization failure increments an observable counter and sensing
continues without local storage, following the source failure policy. The
model's externally owned sector bytes survive this in-process power cycle.
The existing 256-byte MCU checkpoint does not contain the SD image or bus
pointers; a new process must reattach its media and supply their persistence.

The earlier MCU/BMI/radio energy estimates exclude SD. They remain valid only
for the no-SD profile and must not be reported as total node energy when a card
is attached. SD idle/read/write/program current and physical power-switch
leakage need a card-specific profile and measurement. There is no invented SD
current or new total-node estimate in this change.

The Xtensa ABI probe reports 32 bytes for `fw_sd_spi_t` including its 16-byte
bus callbacks. The emulated endpoint is 1656 bytes plus caller-supplied sectors;
it belongs to the host testbench, not to a physical ESP32 card driver. Driver and
record helpers use temporary sector buffers on the stack; nesting may require
about 1 KiB plus call overhead, which needs target stack high-water validation.
The ESP32 fixture compiles these C modules but does not instantiate a physical
SPI bus or card; unused code can be removed by linker garbage collection.

## Verification and next integration

`make sd-test` checks command/data CRC reference vectors, initialization, exact
read/write sectors, independent cards, bounds, absent media, protection, bad
read CRC, bad command CRC, busy timeout, committed data across power cycle,
record corruption, sensor/protobuf records and sleep/wake ordering. A stuck
write blocks a false successful sleep transition. The full regression includes
this test; ASan/UBSan runs use leak detection disabled for sandbox compatibility.
Logs are `results/sd_spi_tests.log`, `sd_spi_full_tests.log`,
`sd_spi_sanitizers.log` and `sd_spi_esp32_build.log`. Target ABI evidence is in
`results/sd_spi_target_sizes.txt`.

Next: a FAT-backed portable storage layer matching the source NDJSON schema,
explicit logging/ring/full-card policy, configuration through protobuf, a
physical SPI/expander adapter, scheduler blocking cost and card-specific power
calibration. These are separate from the working SPI block connection.
