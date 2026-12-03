/*
 * ============================================================
 *  第十五届蓝桥杯单片机 模拟赛 —— 超声波测距报警（满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述（题面为还原版，不确定之处见 题目.md）：
 *    1. 超声波测距（cm），三个界面：测距 A / 参数 P / 记录 E。
 *    2. 参数：下限 0~40、上限 50~90，两种调整模式：
 *         按键模式（P1）：S8 下限 +10 循环，S9 上限 +10 循环；
 *         旋钮模式（P2）：按 S8/S9 时把 RB2 电压对应的档位写入下限/上限。
 *    3. 距离从参数范围内变到范围外，报警次数 +1。
 *    4. L1~L3 指示当前界面；L8：距离在范围内点亮，超出范围 0.1s 闪烁。
 *
 *  跳线：J5 = KBD（矩阵键盘，S4 S5 S8 S9）
 *  资源：定时器1 1ms 节拍；PCA 超声波计时；PCF8591 AIN3（RB2）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "iic.h"
#include "ultrasound.h"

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
unsigned char Ad_Slow_Down = 0;            /* 100ms：RB2 */
unsigned char Ut_Slow_Down = 0;            /* 200ms：超声波 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 测距 1 参数 2 记录 */
unsigned char Para_Mode = 0;               /* 0 按键模式（显示 1），1 旋钮模式（显示 2） */
unsigned char Limit_Down = 10;             /* 参数下限 0~40 */
unsigned char Limit_Up = 60;               /* 参数上限 50~90 */
unsigned int  Distance = 0;                /* cm */
unsigned char Ad_Rb2 = 0;
unsigned char Knob_Level = 0;              /* 旋钮档位 0~4：0~1V→0 … 4~5V→4 */
unsigned char Alarm_Count = 0;             /* 报警次数 */
bit Out_Flag = 0;                          /* 上一次测量是否在范围外（边沿检测用） */

bit Led_Blink = 0;                         /* 0.1s 翻转 */
unsigned char Blink_Count = 0;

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
	case 4:                                      /* S4 界面：测距→参数→记录→测距 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		break;
	case 5:
		if (Seg_Disp_Mode == 1)                  /* 参数界面：切换按键/旋钮模式 */
			Para_Mode ^= 1;
		else if (Seg_Disp_Mode == 2)             /* 记录界面：清零报警次数 */
			Alarm_Count = 0;
		break;
	case 8:                                      /* S8 下限：仅参数界面 */
		if (Seg_Disp_Mode == 1)
		{
			if (Para_Mode == 0)
				Limit_Down = (Limit_Down >= 40) ? 0 : Limit_Down + 10;   /* 0→10→…→40→0 */
			else
				Limit_Down = Knob_Level * 10;                            /* 0/10/20/30/40 */
		}
		break;
	case 9:                                      /* S9 上限：仅参数界面 */
		if (Seg_Disp_Mode == 1)
		{
			if (Para_Mode == 0)
				Limit_Up = (Limit_Up >= 90) ? 50 : Limit_Up + 10;       /* 50→60→…→90→50 */
			else
				Limit_Up = 50 + Knob_Level * 10;                         /* 50/60/70/80/90 */
		}
		break;
	}
}

/* RB2 电压 -> 旋钮档位（100ms） */
void Ad_Proc(void)
{
	if (Ad_Slow_Down < 100) return;
	Ad_Slow_Down = 0;

	Ad_Rb2 = Ad_Read(AD_RB2);
	Knob_Level = Ad_Rb2 / 51;                    /* 电压 = AD/51，取整数部分即档位 */
	if (Knob_Level > 4)
		Knob_Level = 4;                          /* 5.00V 归入 4~5V 档 */
}

/* 超声波测距 + 报警计数（200ms） */
void Ut_Proc(void)
{
	bit out;

	if (Ut_Slow_Down < 200) return;
	Ut_Slow_Down = 0;

	Distance = Ut_Wave_Data();

	/* 只在“范围内 → 范围外”的那一刻计数，持续在范围外不重复计数 */
	out = (Distance < Limit_Down) || (Distance > Limit_Up);
	if (out && !Out_Flag && Alarm_Count < 255)
		Alarm_Count++;
	Out_Flag = out;
}

void Seg_Proc(void)
{
	unsigned char i;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                      /* 测距界面：A    123（3 位，高位熄灭） */
		Seg_Buf[0] = SEG_A;
		Seg_Buf[5] = (Distance >= 100) ? Distance / 100 % 10 : SEG_OFF;
		Seg_Buf[6] = (Distance >= 10) ? Distance / 10 % 10 : SEG_OFF;
		Seg_Buf[7] = Distance % 10;
		break;
	case 1:                                      /* 参数界面：P1 10-60（上下限固定 2 位） */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[1] = Para_Mode + 1;
		Seg_Buf[3] = Limit_Down / 10;
		Seg_Buf[4] = Limit_Down % 10;
		Seg_Buf[5] = SEG_LINE;
		Seg_Buf[6] = Limit_Up / 10;
		Seg_Buf[7] = Limit_Up % 10;
		break;
	case 2:                                      /* 记录界面：E      3（超过 9 次显示 -） */
		Seg_Buf[0] = SEG_E;
		Seg_Buf[7] = (Alarm_Count <= 9) ? Alarm_Count : SEG_LINE;
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 3; i++)
		ucLed[i] = (i == Seg_Disp_Mode);         /* L1 测距 / L2 参数 / L3 记录 */
	ucLed[7] = Out_Flag ? Led_Blink : 1;         /* L8：范围内常亮，范围外 0.1s 闪烁 */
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
	Ad_Slow_Down++;
	if (Ut_Slow_Down < 255) Ut_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Blink_Count >= 100)                   /* 0.1s 闪烁节拍 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

void main(void)
{
	System_Init();

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Ad_Proc();
		Ut_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
