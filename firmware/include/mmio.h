/* Generated from contracts/mmio_map.json. */
#ifndef NEBULA_MMIO_H
#define NEBULA_MMIO_H
#define FW_MMIO_BASE 0x40000000u
#define I2C_CMD 0x000u
#define I2C_ADDR 0x004u
#define I2C_REG 0x008u
#define I2C_LEN 0x00cu
#define I2C_STATUS 0x014u
#define I2C_DATA 0x040u
#define LINK_DATA 0x100u
#define LINK_STATUS 0x104u
#define RADIO_TX_LEN 0x108u
#define RADIO_TX_COMMIT 0x10cu
#define RADIO_RX_LEN 0x110u
#define RADIO_RX_DATA 0x114u
#define RADIO_RX_POP 0x118u
#define RADIO_STATE 0x11cu
#define RADIO_IRQ 0x120u
#define RADIO_ERROR 0x124u
#define TIME_US 0x200u
#define CPU_CYCLES 0x204u
#define TIME_US_HI 0x208u
#define CPU_CYCLES_HI 0x20cu
#define POWER_STATE 0x210u
#define WAKE_DEADLINE_LO 0x214u
#define WAKE_DEADLINE_HI 0x218u
#define CONFIG_MAILBOX 0x300u
#endif
