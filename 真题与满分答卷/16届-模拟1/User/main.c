/*
 * ============================================================
 *  第十六届蓝桥杯单片机 模拟赛 1 —— 带校准的温度监测（上/下触发）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    温度界面  ：C + 温度（= DS18B20 实测值 + 校准值，1 位小数）
 *    校准值界面：E + 校准值（-99~99，默认 0）
 *    参数界面  ：H + 温度参数（-99~99，默认 26）
 *    S4 三个界面循环切换；S5 切换上触发/下触发；
 *    S8 / S9 在校准值、参数界面里减 1 / 加 1（到边界停住）
 *    L1~L3 界面指示；L4 上触发 / L5 下触发；
 *    L8：上触发模式下 温度 > 参数 点亮，下触发模式下 温度 < 参数 点亮
 *
 *  跳线：J5 = KBD（矩阵键盘，用 S4 S5 S8 S9）
 *  资源分配：
 *    定时器1 : 1ms 节拍（扫描、减速）
 *    DS18B20 : 800ms 读一次（只在主循环里读）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "onewire.h"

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
unsigned int  Temp_Slow_Down = 0;          /* 800ms */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 温度界面  1 校准值界面  2 参数界面 */
bit Trigger_Mode = 0;                      /* 0 上触发  1 下触发 */
int Temp_Raw_10x = 0;                      /* DS18B20 实测温度 ×10 */
int Temperature_10x = 0;                   /* 校准后的温度 ×10 = 实测 + 校准值×10 */
int Calib = 0;                             /* 校准值 -99~99（有符号，不能用 unsigned char） */
int Temp_Param = 26;                       /* 温度参数 -99~99 */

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
	case 4:                                  /* S4：温度 -> 校准值 -> 参数 -> 温度 */
		if (++Seg_Disp_Mode >= 3)
			Seg_Disp_Mode = 0;
		break;
	case 5:                                  /* S5：上触发 <-> 下触发 */
		Trigger_Mode = !Trigger_Mode;
		break;
	case 8:                                  /* S8：减 1，-99 停住 */
		if (Seg_Disp_Mode == 1 && Calib > -99)      Calib--;
		if (Seg_Disp_Mode == 2 && Temp_Param > -99) Temp_Param--;
		break;
	case 9:                                  /* S9：加 1，99 停住 */
		if (Seg_Disp_Mode == 1 && Calib < 99)       Calib++;
		if (Seg_Disp_Mode == 2 && Temp_Param < 99)  Temp_Param++;
		break;
	}
	if (Key_Down == 8 || Key_Down == 9)      /* 校准值一改，显示温度立刻跟着变 */
		Temperature_10x = Temp_Raw_10x + Calib * 10;
}

/*
 * 有符号数右对齐显示在 Seg_Buf[..7]：高位熄灭，负号紧贴最高位数字。
 * min_digits：至少显示几位（温度 ×10 显示 "0.5" 这种要 2 位）。
 */
void Seg_Show_Signed(int val, unsigned char min_digits)
{
	unsigned char i = 7;
	unsigned int  a;

	a = (val < 0) ? (unsigned int)(-val) : (unsigned int)val;
	do
	{
		Seg_Buf[i] = a % 10;
		a /= 10;
		i--;
	} while (a || (unsigned char)(7 - i) < min_digits);
	if (val < 0)
		Seg_Buf[i] = SEG_LINE;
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
	case 0:                                  /* 温度：C    25.6 */
		Seg_Buf[0] = SEG_C;
		Seg_Show_Signed(Temperature_10x, 2);
		Seg_Point[6] = 1;
		break;
	case 1:                                  /* 校准值：E     -5 */
		Seg_Buf[0] = SEG_E;
		Seg_Show_Signed(Calib, 1);
		break;
	case 2:                                  /* 参数：H      26 */
		Seg_Buf[0] = SEG_H;
		Seg_Show_Signed(Temp_Param, 1);
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 3; i++)
		ucLed[i] = (i == Seg_Disp_Mode);     /* L1~L3 界面指示 */
	ucLed[3] = (Trigger_Mode == 0);          /* L4 上触发 */
	ucLed[4] = (Trigger_Mode == 1);          /* L5 下触发 */

	if (Trigger_Mode == 0)                   /* L8：比较的是“校准后”的温度 */
		ucLed[7] = (Temperature_10x > Temp_Param * 10);
	else
		ucLed[7] = (Temperature_10x < Temp_Param * 10);
}

void Temp_Proc(void)
{
	if (Temp_Slow_Down < 800) return;
	Temp_Slow_Down = 0;

	Temp_Raw_10x = (int)(rd_temperature() * 10);
	Temperature_10x = Temp_Raw_10x + Calib * 10;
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
	Temp_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);
}

void Delay750ms(void)           /* @12.000MHz */
{
	unsigned char i, j, k;

	i = 35;
	j = 51;
	k = 182;
	do
	{
		do
		{
			while (--k);
		} while (--j);
	} while (--i);
}

void main(void)
{
	System_Init();

	rd_temperature();                        /* 先转换一次，避开上电 85℃ */
	Delay750ms();
	Temp_Raw_10x = (int)(rd_temperature() * 10);
	Temperature_10x = Temp_Raw_10x + Calib * 10;

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Temp_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
