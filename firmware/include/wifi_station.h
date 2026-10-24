#ifndef WIFI_STATION_H
#define WIFI_STATION_H
#include "radio_link.h"
#ifndef NEBULA_MAX_NODES
#define NEBULA_MAX_NODES 32u
#endif
#if NEBULA_MAX_NODES > 62 || NEBULA_MAX_NODES < 1
#error NEBULA_MAX_NODES must be between 1 and 62
#endif
typedef enum { WIFI_OFF,WIFI_SCAN,WIFI_AUTH,WIFI_ASSOC,WIFI_CONNECTED,WIFI_BACKOFF } wifi_state_t;
typedef enum { WIFI_PROBE=1,WIFI_BEACON,WIFI_AUTH_REQ,WIFI_AUTH_OK,WIFI_ASSOC_REQ,WIFI_ASSOC_OK,WIFI_ASSOC_DENIED } wifi_message_t;
typedef struct {
    int16_t rssi_dbm,snr_db;uint16_t rate_mbps,loss_per_mille,ack_loss_per_mille;
} wifi_link_profile_t;
typedef struct {
    wifi_state_t state;uint8_t mac[6],ip[4],request_pending;
    uint64_t due_us,last_beacon_us,transitions,associations,disconnects,timeouts,rejections,beacons;
    uint64_t state_us[6],last_us;
    uint32_t response_timeout_us,retry_us,beacon_timeout_us;
    wifi_link_profile_t link;
} wifi_station_t;
void wifi_station_init(wifi_station_t *,unsigned,uint64_t);
void wifi_station_state(wifi_station_t *,wifi_state_t,uint64_t);
void wifi_station_disconnect(wifi_station_t *,uint64_t);
void wifi_station_tick(wifi_station_t *,uint64_t,int);
int wifi_station_request(const wifi_station_t *,uint64_t);
void wifi_station_sent(wifi_station_t *,uint64_t);
void wifi_station_receive(wifi_station_t *,wifi_message_t,uint64_t);
fw_status_t wifi_link_validate(const wifi_link_profile_t *);
#endif
