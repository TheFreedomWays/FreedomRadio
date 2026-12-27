#ifndef FR_WIFI_H
#define FR_WIFI_H

/* WiFi 链路质量：读 /proc/net/wireless（这台机器上没有 iw）。
 *   行样例： wlan0: 0000   70.  -40.  -256 ...
 *   第三列 = quality，第四列 = level(dBm)。
 * 返回 dBm（负值）；未连上或读不到返回 0，界面按"空信号格"画。
 * 不断言它是"正确"的 dBm 刻度，只当分级依据用（-55/-67/-78/-88 四档）。 */

int fr_wifi_dbm(void);   /* 例：-36；0 = 未知/未连 */
int fr_wifi_up(void);    /* 1 = wlan0 operstate=up */

#endif
