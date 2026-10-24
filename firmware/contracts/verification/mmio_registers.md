> Legacy v0.2 reference. The active proposed target map is contracts/mmio_map.json; the implemented P0 radio is a host model. This file does not certify RTL functionality.

# Register protocol for connecting RV32 firmware to an RTL wrapper (proposed, not supplied by source)

**32-bit little-endian MMIO, base 0x4000_0000**. The hardware slave (or simulator bridge) must match this exactly. Each read/write is a one-word aligned CPU transaction. No HDL, AXI adapter, I2C waveform-level controller or real sensor model is included in this archive.

| Address offset | Name | Access | Semantics |
|---|---|---|---|
| 0x000 | I2C_CMD | W | 1=read, 2=write; accepted only when idle; writing clears DONE and ERROR |
| 0x004 | I2C_ADDR | RW | Seven-bit peripheral address |
| 0x008 | I2C_REG | RW | First register in sensor |
| 0x00C | I2C_LEN | RW | 1 to 16 bytes |
| 0x014 | I2C_STATUS | R | bit0 DONE, bit1 ERROR; becomes stable until next CMD |
| 0x040 + 4*i | I2C_DATA[i] | RW | Byte lane in least significant eight bits for 0<=i<16 |
| 0x100 | LINK_DATA | W | Writes append low byte to TX FIFO |
| 0x104 | LINK_STATUS | R | bit0 TX has space, can accept one byte |
| 0x200 | TIME_US | R | Shared virtual-time microsecond timestamp mod 2^32 |
| 0x204 | CPU_CYCLES | R | Local CPU-cycle counter mod 2^32 |

The I2C command engine must support transactions corresponding to `CHIP_ID=0x24` at 0x00, `INTERNAL_STATUS[3:0]=1` at 0x21, `STATUS.drdy_acc` bit7 at 0x03, and little-endian accel XYZ followed by gyro XYZ in `DATA_8..DATA_19` (0x0C..0x17). Setup writes are issued to 0x7E, 0x59, 0x7D, 0x7C, 0x40, 0x42, 0x41 and 0x43. The 0x59 shortcut is **a virtual-device simplification**; it is NOT a valid replacement for the 0x5E configuration blob on a physical BMI270.

Timing behavior must define NACK, timeout, data-ready, overlap, reset, and transport backpressure. `FW_MMIO_POLL_LIMIT` is CPU poll iterations, **not** microseconds. Host MMIO software behavior is untested against a real RTL implementation.

## Wire frame

```
byte 0 A5   | 1 version=1 | 2 type (1 sample, 2 features, 3 infer) | 3 flags=0
4..5  node_id u16le | 6..9 sequence u32le | 10..13 time_us u32le
14..15 length u16le | 16..(16+length-1) payload | last 2 CRC-16/CCITT-FALSE u16le
```

- Sample: 12-byte payload, six signed `int16` LSB/MSB values (acc X,Y,Z then gyro X,Y,Z).
- Features: 80-byte payload, 20 IEEE-754 binary32 values, LE; `FEATURES_SET_VERSION=1`, original C implementation. RMS and other features based on **acc_x** only, and a 2048-sample window.
- Infer: five bytes: unsigned class + float severity. Frame is **only emitted** if an external inference backend is provided and returns `FW_OK`; none is included.
- Frame is for RTL gateway emulation, **not MQTT nor the protobuf Data2 message**. The bridge must map these typed packets onto a per-node topic/identity before connecting to a physical gateway.

## Assertions to implement in HDL

1. `!CMD` during BUSY, and `DONE` sticky until the next accepted CMD.
2. Each accepted read/write eventually terminates `DONE || ERROR` within configured timeout in non-fault cases.
3. Register read 0x0C yields one coherent 12-byte measurement even if sensor ticks while the bus is occupied.
4. If I2C ERROR, `DATA` registers may be undefined but firmware must not consume them.
5. FIFO ordering and no packet truncation during `LINK_STATUS[0]=0` backpressure.
6. Shared virtual-time monotonicity modulo rollover, per-node sequence monotonicity.
7. Link model must account for frame airtime, queues, collisions and independently injected loss; CPU cycles do not equal on-air delay.

## v0.2: mailbox de configuración dinámica (NUEVO, propuesta FPGA)

El host FPGA/orquestador prepara una nueva configuración en palabras MMIO de 32 bits **little endian**, y escribe `CFG_SEQ` de último. El MCU lee el mailbox, aplica las configuraciones de sensor mediante **transacciones I²C a 0x68**, reconfigura DSP/envío y responde con código de estado y versión aplicada. El host no debe modificar la carga útil mientras `CFG_ACK_SEQ != CFG_SEQ`.

| Offset desde MMIO_BASE | Registro | Dirección platforms/host/MCU | Valor |
|---|---|---|---|
| `0x300` | CFG_SEQ | Host W / MCU R | Secuencia > 0; commit final |
| `0x304` | CFG_VERSION | Host W / MCU R | Versión creciente de configuración |
| `0x308` | CFG_ACC_ODR_X10 | Host W / MCU R | 125...16000 (décimas de Hz) |
| `0x30C` | CFG_GYR_ODR_X10 | Host W / MCU R | 125...32000 |
| `0x310` | CFG_ACC_RANGE_G | Host W / MCU R | 2, 4, 8, 16 |
| `0x314` | CFG_GYR_RANGE_DPS | Host W / MCU R | 125, 250, 500, 1000, 2000 |
| `0x318` | CFG_ACC_AVG | Host W / MCU R | 0=compatibilidad, promedio 4; 2..128 |
| `0x31C` | CFG_RPM_MILLI | Host W / MCU R | RPM x 1000 |
| `0x320` | CFG_STREAM | Host W / MCU R | 0/1 |
| `0x324` | CFG_SEND_INTERVAL_MS | Host W / MCU R | 0 = cada muestra; max 3600000 |
| `0x328` | CFG_FEATURES_MODE | Host W / MCU R | 0=default on,1=on,2=off |
| `0x340` | CFG_ACK_SEQ | MCU W / Host R | Misma secuencia que CFG_SEQ; **se escribe al final** |
| `0x344` | CFG_ACK_STATUS | MCU W / Host R | `int32_t`: 0 éxito, negativo error |
| `0x348` | CFG_APPLIED_VERSION | MCU W / Host R | Versión que quedó activa |

**ACK ordering:** MCU escribe `CFG_ACK_STATUS`, luego `CFG_APPLIED_VERSION`, y por último `CFG_ACK_SEQ`. El host debe observar `CFG_ACK_SEQ` como commit. En un SoC con cachés, buses con reordenamiento o reloj cruzado, imponer barreras/mapeo no cacheable y handshake CDC. El software C por sí solo **no demuestra** la atomicidad física.

**Inicialización del mapa:** el host debe limpiar `CFG_SEQ` y `CFG_ACK_SEQ` al reset o implementar sincronización de sesión; v0.2 supone ambos empiezan en cero. El contador y los estados no están calibrados contra una FPGA real.

**Aserciones adicionales:** no se acepta comando con versión <= la activa; `CFG_ACK_SEQ` confirma exactamente una solicitud; el `ACC_CONF` observado sobre el bus debe concordar con `CFG_ACC_ODR_X10` y `CFG_ACC_AVG`; una modificación de configuración de sensor exige reiniciar la ventana DSP; la configuración debe afectar el reloj de actualización del sensor RTL pero no la señal física del regresor.
