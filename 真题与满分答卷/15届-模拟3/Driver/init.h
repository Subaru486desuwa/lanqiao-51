#ifndef __INIT_H__
#define __INIT_H__

#include <STC15F2K60S2.H>

/* 上电初始化：关闭 LED、蜂鸣器、继电器、电机（必须是 main 里第一句） */
void System_Init(void);

#endif
