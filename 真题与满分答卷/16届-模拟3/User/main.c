/*
 * ============================================================
 *  第十六届蓝桥杯单片机 模拟赛 3 —— 湿度控制继电器
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    湿度界面    ：C + 湿度（RB2 电压模拟：≤1V 为 10%，≥4V 为 90%，中间线性）
 *    湿度参数界面：E + 湿度参数（30~90%，步进 5，默认 50）
 *    时间间隔界面：H + 继电器吸合时间（1~10s，步进 1，默认 3）
 *    S4 三个界面循环切换；S5 启动/暂停继电器工作模式；
 *    S8 / S9 在参数界面减 / 加（到边界循环）
 *    继电器工作模式：湿度从“≥参数”变为“<参数”时吸合，吸合“时间间隔”秒后断开；
 *                    持续低于参数不重复吸合，湿度回到 ≥ 参数后才允许下一次；
 *                    暂停时继电器立即断开、计时复位
 *    L1~L3 界面指示；L8 继电器工作模式（启动）指示
 *
 *  跳线：J5 = KBD（矩阵键盘，用 S4 S5 S8 S9）
 *  资源分配：
 *    定时器1 : 1ms 节拍（扫描、减速、继电器吸合计时）
 *    PCF8591 : 100ms 读一次 AIN3（只在主循环里读）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "iic.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Data_Slow_Down = 100;        /* 100ms（初值 100：上电第一圈就采一次） */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 湿度界面  1 湿度参数界面  2 时间间隔界面 */
unsigned char Ad_Rb2 = 0;
unsigned char Humidity = 10;               /* 湿度 % */
unsigned char Humi_Param = 50;             /* 湿度参数 30~90 */
unsigned char Time_Param = 3;              /* 继电器吸合时间 1~10 s */

bit Relay_Run = 0;                         /* 继电器工作模式：0 暂停  1 启动 */
bit Relay_Armed = 1;                       /* 1：允许触发（湿度回到 ≥ 参数后重新置 1） */
bit Relay_Busy = 0;                        /* 1：继电器正处于吸合计时中 */
bit Relay_Start = 0;                       /* 主循环置 1，通知中断装载计时值 */
unsigned int Relay_Load = 0;               /* 本次吸合时长 ms（触发时锁定，中途改参数不影响本次） */
unsigned int Relay_Ms = 0;                 /* 剩余吸合时间 ms（只在中断里读写） */

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	switch (Key_Down)
	{
	case 4:                                  /* S4：湿度 -> 湿度参数 -> 时间间隔 -> 湿度 */
		if (++Seg_Disp_Mode >= 3)
			Seg_Disp_Mode = 0;
		break;
	case 5:                                  /* S5：启动 / 暂停 继电器工作模式 */
		Relay_Run = !Relay_Run;
		Relay_Start = 0;                     /* 不管启动还是暂停，都从头开始 */
		Relay_Busy  = 0;
		Relay_Armed = 1;
		break;
	case 8:                                  /* S8：减 */
		if (Seg_Disp_Mode == 1)
			Humi_Param = (Humi_Param > 30) ? Humi_Param - 5 : 90;
		else if (Seg_Disp_Mode == 2)
			Time_Param = (Time_Param > 1) ? Time_Param - 1 : 10;
		break;
	case 9:                                  /* S9：加 */
		if (Seg_Disp_Mode == 1)
			Humi_Param = (Humi_Param < 90) ? Humi_Param + 5 : 30;
		else if (Seg_Disp_Mode == 2)
			Time_Param = (Time_Param < 10) ? Time_Param + 1 : 1;
		break;
	}
}

void Seg_Proc(void)
{
	unsigned char i, val;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:  Seg_Buf[0] = SEG_C; val = Humidity;   break;   /* C      45 */
	case 1:  Seg_Buf[0] = SEG_E; val = Humi_Param; break;   /* E      50 */
	default: Seg_Buf[0] = SEG_H; val = Time_Param; break;   /* H       3 */
	}
	Seg_Buf[6] = (val >= 10) ? val / 10 % 10 : SEG_OFF;     /* 十位为 0 熄灭 */
	Seg_Buf[7] = val % 10;
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 3; i++)
		ucLed[i] = (i == Seg_Disp_Mode);     /* L1~L3 界面指示 */
	ucLed[7] = Relay_Run;                    /* L8 工作模式启动 */

	Relay(Relay_Run && Relay_Busy);
}

/*
 * 湿度换算（RB2 电压 U 模拟湿度传感器）：
 *   U ≤ 1V : 10%       U ≥ 4V : 90%
 *   之间   : H = 10 + 80 × (U - 1) / 3
 * 用 AD 值直接算（U = ad / 51）：H = 10 + (ad - 51) × 80 / 153
 */
void Data_Proc(void)
{
	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Ad_Rb2 = Ad_Read(AD_RB2);
	if (Ad_Rb2 <= 51)
		Humidity = 10;
	else if (Ad_Rb2 >= 204)
		Humidity = 90;
	else
		Humidity = 10 + (unsigned int)(Ad_Rb2 - 51) * 80 / 153;
}

/* 继电器触发逻辑（边沿 + 定时），不管当前在哪个界面都在运行 */
void Relay_Proc(void)
{
	bit cond;

	cond = (Humidity < Humi_Param);
	if (!cond)
		Relay_Armed = 1;                     /* 湿度回到 ≥ 参数，允许下一次吸合 */

	if (Relay_Run && cond && Relay_Armed && !Relay_Busy)
	{
		Relay_Armed = 0;                     /* 持续低于参数不重复吸合 */
		Relay_Load  = Time_Param * 1000;     /* 顺序不能反：先装载、再通知中断、最后置忙 */
		Relay_Start = 1;
		Relay_Busy  = 1;
	}
}

/* ============================================================ */
void Timer1_Init(void)          /* 1 毫秒@12.000MHz */
{
	AUXR &= 0xBF;
	TMOD &= 0x0F;
	TL1 = 0x18;
	TH1 = 0xFC;
	TF1 = 0;
	TR1 = 1;
	ET1 = 1;
	EA = 1;
}

void Timer1_Isr(void) interrupt 3
{
	Key_Slow_Down++;
	Seg_Slow_Down++;
	Data_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (Relay_Start)                         /* 继电器吸合计时 */
	{
		Relay_Start = 0;
		Relay_Ms = Relay_Load;
	}
	else if (Relay_Busy)
	{
		if (Relay_Ms) Relay_Ms--;
		if (Relay_Ms == 0) Relay_Busy = 0;
	}
}

void main(void)
{
	System_Init();

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Relay_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
