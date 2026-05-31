#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include "config.h"

extern QueueHandle_t g_data_queue;

void task_manager_init();
bool task_manager_send(const DataMessage& msg, int timeout_ms);
