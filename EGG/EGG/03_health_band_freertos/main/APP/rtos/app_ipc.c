/**
 ****************************************************************************************************
 * @file        app_ipc.c
 * @brief       双核任务间通信对象实现
 ****************************************************************************************************
 */

#include "app_ipc.h"

#include "esp_log.h"

#define TAG     "app_ipc"

/*==============================================================================
 *  队列深度
 *  - 命令队列 8 条: 界面点按钮的频率极低, 8 条足够
 *  - 运动 16 点: 50 Hz 采样, 320 ms 缓冲
 *  - PPG  64 点: 100 Hz 采样, 640 ms 缓冲(算法偶尔被抢占也不会丢数据)
 *  - 体温  4 点: 1 Hz 采样
 *============================================================================*/
#define Q_LEN_CMD               8
#define Q_LEN_MOTION            16
#define Q_LEN_PPG               64
#define Q_LEN_TEMP              4

static QueueHandle_t        s_q_cmd     = NULL;
static QueueHandle_t        s_q_motion  = NULL;
static QueueHandle_t        s_q_ppg     = NULL;
static QueueHandle_t        s_q_temp    = NULL;
static EventGroupHandle_t   s_evt       = NULL;
static TaskHandle_t         s_comm_task = NULL;

/**
 * @brief   创建全部 IPC 对象
 * @note    必须在任何任务启动前调用一次; 重复调用无副作用
 */
void app_ipc_init(void)
{
    if (s_q_cmd != NULL)
    {
        return;
    }

    s_q_cmd    = xQueueCreate(Q_LEN_CMD,    sizeof(app_cmd_t));
    s_q_motion = xQueueCreate(Q_LEN_MOTION, sizeof(motion_sample_t));
    s_q_ppg    = xQueueCreate(Q_LEN_PPG,    sizeof(ppg_sample_t));
    s_q_temp   = xQueueCreate(Q_LEN_TEMP,   sizeof(int16_t));
    s_evt      = xEventGroupCreate();

    configASSERT(s_q_cmd != NULL);
    configASSERT(s_q_motion != NULL);
    configASSERT(s_q_ppg != NULL);
    configASSERT(s_q_temp != NULL);
    configASSERT(s_evt != NULL);

    ESP_LOGI(TAG, "IPC 就绪: cmd=%d motion=%d ppg=%d temp=%d",
             Q_LEN_CMD, Q_LEN_MOTION, Q_LEN_PPG, Q_LEN_TEMP);
}

/*==============================================================================
 *  命令队列(核 1 → 核 0)
 *============================================================================*/

/**
 * @brief   界面侧投递一条命令
 * @param   id   : 命令字
 * @param   arg  : 参数
 * @param   wait : 队列满时的最长等待节拍, 0 表示不等待
 * @retval  pdTRUE 投递成功
 */
BaseType_t app_cmd_post(app_cmd_id_t id, uint32_t arg, TickType_t wait)
{
    app_cmd_t cmd;

    if (s_q_cmd == NULL)
    {
        return pdFALSE;
    }

    cmd.id  = id;
    cmd.arg = arg;

    return xQueueSend(s_q_cmd, &cmd, wait);
}

/**
 * @brief   sys 任务取出命令
 * @param   out  : 输出
 * @param   wait : 等待节拍
 * @retval  pdTRUE 取到命令
 */
BaseType_t app_cmd_fetch(app_cmd_t *out, TickType_t wait)
{
    if (s_q_cmd == NULL || out == NULL)
    {
        return pdFALSE;
    }

    return xQueueReceive(s_q_cmd, out, wait);
}

/*==============================================================================
 *  事件组(核 0 → 核 1)
 *============================================================================*/

/**
 * @brief   置位事件(核 0 的各个任务调用)
 * @param   bits : APP_EVT_xxx 组合
 */
void app_evt_set(uint32_t bits)
{
    if (s_evt != NULL)
    {
        xEventGroupSetBits(s_evt, bits);
    }
}

/**
 * @brief   等待事件(核 1 的界面任务调用)
 * @note    采用"取到就清位"语义: 同类事件会被合并, 界面只需要知道"有变化",
 *          不需要知道变化了几次 —— 这正是事件组比队列更适合刷新的地方
 * @param   bits : 关心的事件位
 * @param   wait : 最长等待节拍
 * @retval  实际置位的事件
 */
EventBits_t app_evt_wait(uint32_t bits, TickType_t wait)
{
    if (s_evt == NULL)
    {
        return 0;
    }

    return xEventGroupWaitBits(s_evt, bits, pdTRUE, pdFALSE, wait);
}

/*==============================================================================
 *  采样队列(传感器 → 算法)
 *  说明: 队列满时丢弃"新样本"而不是阻塞采集任务 —— 宁可丢一个点, 不能拖慢采样节拍
 *============================================================================*/

BaseType_t app_sample_push_motion(const motion_sample_t *s)
{
    if (s_q_motion == NULL || s == NULL)
    {
        return pdFALSE;
    }

    return xQueueSend(s_q_motion, s, 0);
}

BaseType_t app_sample_pop_motion(motion_sample_t *s, TickType_t wait)
{
    if (s_q_motion == NULL || s == NULL)
    {
        return pdFALSE;
    }

    return xQueueReceive(s_q_motion, s, wait);
}

BaseType_t app_sample_push_ppg(const ppg_sample_t *s)
{
    if (s_q_ppg == NULL || s == NULL)
    {
        return pdFALSE;
    }

    return xQueueSend(s_q_ppg, s, 0);
}

BaseType_t app_sample_pop_ppg(ppg_sample_t *s, TickType_t wait)
{
    if (s_q_ppg == NULL || s == NULL)
    {
        return pdFALSE;
    }

    return xQueueReceive(s_q_ppg, s, wait);
}

BaseType_t app_sample_push_temp(int16_t temp_x10)
{
    if (s_q_temp == NULL)
    {
        return pdFALSE;
    }

    return xQueueSend(s_q_temp, &temp_x10, 0);
}

BaseType_t app_sample_pop_temp(int16_t *temp_x10, TickType_t wait)
{
    if (s_q_temp == NULL || temp_x10 == NULL)
    {
        return pdFALSE;
    }

    return xQueueReceive(s_q_temp, temp_x10, wait);
}

/*==============================================================================
 *  任务通知(sys → comm)
 *============================================================================*/

/**
 * @brief   comm 任务登记句柄
 */
void app_comm_bind(TaskHandle_t task)
{
    s_comm_task = task;
}

/**
 * @brief   通知 comm 任务立即同步
 * @note    任务通知不需要额外的内核对象, 直接写目标任务的通知值, 比二值信号量更快
 */
void app_comm_notify(void)
{
    if (s_comm_task != NULL)
    {
        xTaskNotifyGive(s_comm_task);
    }
}

/*==============================================================================
 *  队列水位查询
 *============================================================================*/

/**
 * @brief   查询各队列当前积压的消息数
 * @note    监控任务用它观察"采集→算法"这条流水线的背压情况:
 *          如果 PPG 队列长期接近 64, 说明算法任务吃不消, 需要调优先级或精简算法
 */
void app_ipc_stats(uint16_t *cmd, uint16_t *motion, uint16_t *ppg, uint16_t *temp)
{
    if (cmd    != NULL) *cmd    = (uint16_t)uxQueueMessagesWaiting(s_q_cmd);
    if (motion != NULL) *motion = (uint16_t)uxQueueMessagesWaiting(s_q_motion);
    if (ppg    != NULL) *ppg    = (uint16_t)uxQueueMessagesWaiting(s_q_ppg);
    if (temp   != NULL) *temp   = (uint16_t)uxQueueMessagesWaiting(s_q_temp);
}
