#ifndef FR_PATHS_H
#define FR_PATHS_H

/* app 目录：优先 $FREEDOM_RADIO_HOME，其次 /data/store/apps/freedom-radio */
const char *fr_app_dir(void);

/* 可写数据目录：<app>/data，启动时创建 */
const char *fr_data_dir(void);

/* 日志：写 <app>/freedom-radio.log，同时回显到 stderr（方便 SSH 直接看） */
int  fr_log_open(void);
void fr_logf(const char *fmt, ...);

#endif
