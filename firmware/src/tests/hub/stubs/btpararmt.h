// Test stub: declarations btparahub.cpp gets from btpararmt.h / ble.h / defines.h
#pragma once
#include "zstub.h"
#define BT_MIN_CONN_INTER_MASTER 6
#define BT_MAX_CONN_INTER_MASTER 6
#define BT_CONN_LOST_TIME 100
extern volatile bool bleconnected;
extern struct bt_uuid_16 ccc, frskyserv, frskychar;
bool leparamrequested(struct bt_conn *, struct bt_le_conn_param *);
void leparamupdated(struct bt_conn *, uint16_t, uint16_t, uint16_t);
void lephyupdated(struct bt_conn *, struct bt_conn_le_phy_info *);
void btChannelsDecoded(uint16_t *channels);
