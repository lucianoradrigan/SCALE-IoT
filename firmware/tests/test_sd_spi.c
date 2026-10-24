#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fleet.h"
#include "mcu_controller.h"
#include "fw_sd_record.h"
static fleet_t fleet;
static uint8_t image[2][8*FW_SD_SECTOR_BYTES];
static uint8_t data[FW_SD_SECTOR_BYTES],out[FW_SD_SECTOR_BYTES];
static void sector_tests(void) {
    assert(fw_sd_crc7((const uint8_t[]){0x40,0,0,0,0},5)==0x95);
    assert(fw_sd_crc7((const uint8_t[]){0x48,0,0,1,0xaa},5)==0x87);
    assert(fw_sd_crc16((const uint8_t*)"123456789",9)==0x31c3);
    fleet_init(&fleet,2,731);
    memset(image,0xff,sizeof image);
    for(unsigned i=0;i<2;i++)assert(fleet_sd_attach(&fleet,i,image[i],8,1)==FW_OK);
    host_node_t *n=&fleet.nodes[0];
    assert(n->sd.ready&&n->sd_card.hz==FW_SD_RUN_HZ&&n->sd_card.startup_clocks>=80);
    assert(n->sd_card.commands[0]&&n->sd_card.commands[8]&&n->sd_card.commands[41]&&n->sd_card.crc_enabled);
    for(unsigned i=0;i<sizeof data;i++)data[i]=(uint8_t)(i*37+11);
    assert(fw_sd_spi_write(&n->sd,2,data)==FW_OK);
    assert(!n->sd_card.selected&&!n->sd_card.pending_commit&&n->sd_card.writes==1);
    memset(out,0,sizeof out);assert(fw_sd_spi_read(&n->sd,2,out)==FW_OK);
    assert(memcmp(out,data,sizeof out)==0&&memcmp(image[0]+2*512,data,512)==0);
    assert(fw_sd_spi_read(&fleet.nodes[1].sd,2,out)==FW_OK);
    for(unsigned i=0;i<sizeof out;i++)assert(out[i]==0xff);
    memset(out,0xa7,sizeof out);n->sd_card.corrupt_read_crc=1;
    assert(fw_sd_spi_read(&n->sd,2,out)==FW_E_IO);
    for(unsigned i=0;i<sizeof out;i++)assert(out[i]==0xa7);
    assert(fw_sd_spi_read(&n->sd,8,out)==FW_E_IO&&!n->sd_card.selected);
    n->sd_card.write_protected=1;
    assert(fw_sd_spi_write(&n->sd,3,data)==FW_E_IO);assert(image[0][3*512]==0xff);
    n->sd_card.write_protected=0;n->sd_card.stuck_busy=1;
    uint64_t bytes=n->sd_card.bytes;
    assert(fw_sd_spi_write(&n->sd,3,data)==FW_E_TIMEOUT);
    assert(n->sd_card.bytes-bytes<5000&&n->sd_card.pending_commit&&image[0][3*512]==0xff);
    n->sd_card.stuck_busy=0;assert(fw_sd_spi_sync(&n->sd)==FW_OK);
    assert(!n->sd_card.pending_commit&&memcmp(image[0]+3*512,data,512)==0);
    assert(n->sd_card.budget_us>0&&n->sd_card.bytes>0);
    puts("PASS SPI mode-0 SDHC init, CRC vectors, 512-byte I/O, bounds, CRC failure atomic output, write protection, busy timeout and independent cards");
}
static void sensor_record_test(void) {
    host_node_t *n=&fleet.nodes[0];host_bind(n);fleet_advance(&fleet,5000);
    uint8_t packet[FW_PROTOBUF_MAX],loaded[FW_PROTOBUF_MAX];size_t size=0,length=0;
    assert(fw_proto_data2(n->app.cfg.device_id,&n->app.last_sample,0,0,packet,sizeof packet,&size)==FW_OK);
    assert(fw_sd_record_store(&n->sd,4,27,n->now,packet,size)==FW_OK);
    uint32_t sequence=0;uint64_t timestamp=0;
    assert(fw_sd_record_load(&n->sd,4,&sequence,&timestamp,loaded,sizeof loaded,&length)==FW_OK);
    assert(sequence==27&&timestamp==n->now&&length==size&&!memcmp(packet,loaded,size));
    /* Storage CRC catches corruption of backing media even when the card
     * computes a valid SPI data CRC over the corrupted sector. */
    image[0][4*512+30]^=1;sequence=99;
    assert(fw_sd_record_load(&n->sd,4,&sequence,&timestamp,loaded,sizeof loaded,&length)==FW_E_IO&&sequence==99);
    uint8_t command[6]={0x51,0,0,0,2,0},reply[6];fw_spi_bus_t *bus=&n->sd.bus;
    assert(bus->select(bus->context,1)==FW_OK);
    assert(bus->transfer(bus->context,command,reply,sizeof command)==FW_OK);
    uint8_t dummy=0xff,status;
    assert(bus->transfer(bus->context,&dummy,&status,1)==FW_OK&&status==8);
    assert(bus->select(bus->context,0)==FW_OK);
    puts("PASS actual sensor -> MCU Data2 protobuf -> SPI sector record -> verified readback; media corruption and command CRC errors");
}
static void absence_and_power(void) {
    sd_spi_model_t model;fw_sd_spi_t driver;
    sd_spi_model_init(&model,image[0],8);model.present=0;
    fw_spi_bus_t bus=sd_spi_model_bus(&model);
    assert(fw_sd_spi_init(&driver,&bus)==FW_E_TIMEOUT&&!driver.ready&&!model.selected);
    model.present=1;assert(fw_sd_spi_init(&driver,&bus)==FW_OK);
    model.stuck_busy=1;assert(fw_sd_spi_write(&driver,5,data)==FW_E_TIMEOUT);
    sd_spi_model_power(&model,0);assert(model.aborted_writes==1&&!model.pending_commit);
    sd_spi_model_power(&model,1);model.stuck_busy=0;
    assert(fw_sd_spi_init(&driver,&bus)==FW_OK);
    assert(fw_sd_spi_read(&driver,2,out)==FW_OK&&memcmp(out,data,512)==0);
    puts("PASS absent card bounded initialization; committed sectors survive power cycle; unfinished write is not reported complete");
}
static void sleep_test(void) {
    fleet_init(&fleet,1,615);host_node_t *n=&fleet.nodes[0];host_bind(n);
    assert(fleet_sd_attach(&fleet,0,image[0],8,1)==FW_OK);
    assert(fw_sd_spi_write(&n->sd,1,data)==FW_OK);
    fw_node_command_t cmd={0};cmd.sensor=(fw_control_cmd_t){1,16000,4000,8,500,4,1,1,1800000,10};
    fw_mcu_policy_t policy={0};policy.telemetry=FW_TELEMETRY_RAW;
    policy.operation=FW_RUN_DUTY_CYCLED;policy.cycles_per_wake=1;policy.sleep_time_s=1;policy.max_awake_ms=5000;
    assert(fw_mcu_configure(&n->app,&n->services,&n->acquisition,&cmd,&policy,0)==FW_OK);
    fleet_advance(&fleet,100000);
    assert(n->services.power.state==FW_POWER_SLEEP&&!n->sd.ready&&!n->sd_card.powered);
    uint64_t bytes=n->sd_card.bytes;fleet_advance(&fleet,n->wake_at_us-125);assert(n->sd_card.bytes==bytes);
    fleet_advance(&fleet,n->wake_at_us+1000);
    assert(n->sd.ready&&n->sd_card.powered&&!n->sd_init_errors);
    assert(fw_sd_spi_read(&n->sd,1,out)==FW_OK&&memcmp(out,data,512)==0);
    /* A stuck card must prevent a false successful low-power transition. */
    n->sd_card.stuck_busy=1;n->sd_card.busy_bytes=1;
    fw_power_transition(&n->services.power,FW_POWER_DRAIN,n->now);n->services.power.deadline_us=n->now;
    fleet_advance(&fleet,fleet.now+1000);
    assert(n->services.power.state==FW_POWER_FAULT&&n->sd_card.powered);
    puts("PASS coordinator SD sync-before-sleep, optional power gate, no asleep SPI traffic, wake reinit and blocked sleep on stuck write");
}
int main(void){sector_tests();sensor_record_test();absence_and_power();sleep_test();return 0;}
