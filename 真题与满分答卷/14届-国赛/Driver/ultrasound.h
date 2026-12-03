#ifndef __ULTRASOUND_H__
#define __ULTRASOUND_H__

#include <STC15F2K60S2.H>

/*
 * 用 PCA 计时（CMOD=0x00 -> SYSclk/12 = 1MHz，1 计数 = 1us）。
 * 【本题改动】声速由工厂模式参数给出：Ut_Wave_Data(speed)，speed 单位 m/s（10~9990），
 * 返回距离（cm，封顶 9999）；无回波/超时返回 ULT_NO_ECHO（任何声速下 999 都可能是真实距离，不能再用它当标志）。
 * 主循环里调用，不要放进中断；两次测量间隔建议 ≥100ms。
 */
#define ULT_NO_ECHO  0xFFFF
unsigned int Ut_Wave_Data(unsigned int speed);

/* 只返回回波时间（us），需要自定义声速（温度补偿/题目给定速度）时用：
 * 距离(cm) = time * speed(m/s) / 20000 */
unsigned int Ut_Wave_Time(void);

#endif
