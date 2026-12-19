/**
 ****************************************************************************************************
 * @file        task_comm.c
 * @brief       数据打包上传任务(核 0, 任务通知驱动)
 ****************************************************************************************************
 * @attention
 *
 *  这个任务平时一直阻塞(ulTaskNotifyTake), 不占 CPU;
 *  到同步时刻, sys 任务用 xTaskNotifyGive() 直接唤醒它 —— 比二值信号量少一个内核对象,
 *  而且能携带"通知值", 是 FreeRTOS 里最轻量的一对一同步方式。
 *
 *  唤醒后把当前健康数据打包成 13 字节的 TLV 报文(带 CRC16), 模拟一次 BLE 上传,
 *  顺便把结果写回数据层(sync_ok), 界面右上角的同步图标据此变化。
 *
 *  接真实硬件时, 把"模拟传输耗时"换成 BLE/WiFi 的实际发送即可, 任务结构不用改。
 *
 ****************************************************************************************************
 */

#include "app_tasks.h"

#include "esp_log.h"

#include "app_data.h"
#include "app_ipc.h"

#define TAG                 "task_comm"
#define SYNC_TIMEOUT_MS     120000      /* 兜底: 2 分钟没被通知也醒一次 */
#define TX_TIME_MS          30          /* 模拟一次无线传输耗时 */
#define PKT_LEN             13

/**
 * @brief   CRC16-CCITT(0x1021) 计算
 */
static uint16_t crc16_ccitt(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFF;

    for (uint32_t i = 0; i < len; i++)
    {
        crc ^= (uint16_t)data[i] << 8;

        for (int b = 0; b < 8; b++)
        {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }

    return crc;
}

/**
 * @brief   把当前数据打成 13 字节报文
 * @param   pkt : 输出缓冲区
 * @param   d   : 数据快照
 */
static void build_packet(uint8_t *pkt, const app_data_t *d)
{
    pkt[0]  = 0xA5;                                     /* 帧头 */
    pkt[1]  = 0x01;                                     /* 版本 */
    pkt[2]  = (uint8_t)(d->steps >> 8);                 /* 步数 高字节 */
    pkt[3]  = (uint8_t)(d->steps & 0xFF);               /* 步数 低字节 */
    pkt[4]  = d->hr_bpm;                                /* 心率 */
    pkt[5]  = d->spo2;                                  /* 血氧 */
    pkt[6]  = d->hr_quality;                            /* 信号质量 */
    pkt[7]  = (uint8_t)((uint16_t)d->temp_x10 >> 8);    /* 体温 高字节 */
    pkt[8]  = (uint8_t)((uint16_t)d->temp_x10 & 0xFF);  /* 体温 低字节 */
    pkt[9]  = (uint8_t)(d->sit_minutes >> 8);           /* 久坐分钟 高字节 */
    pkt[10] = (uint8_t)(d->sit_minutes & 0xFF);         /* 久坐分钟 低字节 */

    uint16_t crc = crc16_ccitt(pkt, PKT_LEN - 2);

    pkt[11] = (uint8_t)(crc >> 8);
    pkt[12] = (uint8_t)(crc & 0xFF);
}

void task_comm(void *arg)
{
    (void)arg;

    uint32_t tx_count = 0;

    /* 登记自己的任务句柄, 供 sys 任务发任务通知 */
    app_comm_bind(xTaskGetCurrentTaskHandle());

    ESP_LOGI(TAG, "启动: core=%d prio=%u, 等待同步通知",
             xPortGetCoreID(), (unsigned)uxTaskPriorityGet(NULL));

    for (;;)
    {
        /* 阻塞等待通知: 超时说明长时间没数据要传, 直接继续等 */
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(SYNC_TIMEOUT_MS)) == 0)
        {
            continue;
        }

        app_data_t d;
        uint8_t    pkt[PKT_LEN];

        app_data_snapshot(&d);
        build_packet(pkt, &d);

        /* 模拟无线传输耗时(期间让出 CPU, 不影响核 0 上的其他任务) */
        vTaskDelay(pdMS_TO_TICKS(TX_TIME_MS));

        app_data_set_sync(true);
        tx_count++;

        ESP_LOGI(TAG, "同步 #%u: %u 字节  steps=%u hr=%u spo2=%u temp=%d.%d crc=%02X%02X",
                 (unsigned)tx_count, (unsigned)PKT_LEN,
                 (unsigned)d.steps, (unsigned)d.hr_bpm, (unsigned)d.spo2,
                 (int)(d.temp_x10 / 10), (int)(d.temp_x10 % 10),
                 pkt[11], pkt[12]);
    }
}
