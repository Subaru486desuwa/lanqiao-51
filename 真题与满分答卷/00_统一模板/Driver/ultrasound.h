#ifndef __ULTRASOUND_H__
#define __ULTRASOUND_H__

#include <STC15F2K60S2.H>

/*
 * 用 PCA 计时（CMOD=0x00 -> SYSclk/12 = 1MHz，1 计数 = 1us）。
 * 返回距离（cm，声速按 340m/s），超出量程/无回波返回 999。
 * 主循环里调用，不要放进中断；两次测量间隔建议 ≥100ms。
 */
unsigned int Ut_Wave_Data(void);

/* 只返回回波时间（us），需要自定义声速（温度补偿/题目给定速度）时用：
 * 距离(cm) = time * speed(m/s) / 20000 */
unsigned int Ut_Wave_Time(void);

#endif
