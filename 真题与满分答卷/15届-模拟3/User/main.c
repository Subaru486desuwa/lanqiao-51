/*
 * ============================================================
 *  第十五届蓝桥杯单片机 模拟赛 3 —— 频率/周期与温度测量
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    信号界面：P + 频率(Hz) 或 周期(us)，S5 切换频率/周期
 *    温度界面：C + 温度，S5 切换“1 位小数 / 整数”显示
 *    S4 切换界面；S9 恢复初始显示（信号界面、频率、1 位小数）
 *    L1 信号界面 / L2 温度界面 / L3 频率周期切换后点亮 1s /
 *    L8 温度 > 30℃ 时以 0.1s 间隔闪烁
 *
 *  跳线：J5 = KBD（矩阵键盘，用 S4 S5 S9），J13 短接 P34-SIGNAL
 *  资源分配：
 *    定时器0 : 计数器模式，对 P34（NE555）脉冲计数
 *    定时器1 : 1ms 节拍（扫描、减速、1s 闸门、L3 计时、闪烁）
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
unsigned char Seg_Disp_Mode = 0;           /* 0 信号界面  1 温度界面 */
bit Signal_Mode = 0;                       /* 信号界面：0 频率  1 周期 */
bit Temp_Mode = 0;                         /* 温度界面：0 一位小数  1 整数 */

unsigned int  Freq = 0;                    /* 频率 Hz（中断里每 1s 更新） */
unsigned int  Time_1s = 0;                 /* 1s 闸门计时 */
int           Temperature_10x = 0;         /* 温度 ×10 */

bit L3_Start = 0;                          /* 主循环置 1，中断里开始 1s 计时 */
bit L3_On = 0;                             /* 中断给出：L3 是否处于点亮的 1s 内 */
unsigned int  L3_Time = 0;                 /* L3 剩余点亮时间 ms（只在中断里读写） */

bit Led_Blink = 0;                         /* 0.1s 翻转一次 */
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
	case 4:                                  /* S4：信号界面 <-> 温度界面 */
		Seg_Disp_Mode ^= 1;
		break;
	case 5:                                  /* S5：切换当前界面的显示方式 */
		if (Seg_Disp_Mode == 0)
		{
			Signal_Mode = !Signal_Mode;
			L3_Start = 1;                    /* 频率/周期切换 -> L3 点亮 1s（重新计时） */
		}
		else
			Temp_Mode = !Temp_Mode;
		break;
	case 9:                                  /* S9：恢复初始显示状态 */
		Seg_Disp_Mode = 0;
		Signal_Mode = 0;
		Temp_Mode = 0;
		break;
	}
}

/* 把 val 右对齐显示在 Seg_Buf[first..7]，高位熄灭（最低位永远显示） */
void Seg_Show_Num(unsigned long val, unsigned char first)
{
	unsigned char i = 7;

	do
	{
		Seg_Buf[i] = val % 10;
		val /= 10;
	} while (val && i-- > first);
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int  f;
	int t;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	if (Seg_Disp_Mode == 0)                  /* ---------- 信号界面 ---------- */
	{
		Seg_Buf[0] = SEG_P;
		f = Freq;
		if (Signal_Mode == 0)
			Seg_Show_Num(f, 1);              /* 频率 Hz */
		else if (f != 0)
			Seg_Show_Num(1000000UL / f, 1);  /* 周期 us = 10^6 / f（长整型，主循环里算） */
		else
			Seg_Show_Num(0, 1);              /* 没有信号：不能除 0 */
	}
	else                                     /* ---------- 温度界面 ---------- */
	{
		Seg_Buf[0] = SEG_C;
		t = Temperature_10x;
		if (t < 0) t = 0;                    /* 题目只考虑室温，负温度按 0 显示 */
		if (Temp_Mode == 0)                  /* 一位小数：   25.6 */
		{
			Seg_Buf[5] = (t >= 100) ? t / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = t / 10 % 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = t % 10;
		}
		else                                 /* 整数（舍去小数）：25 */
		{
			t /= 10;
			Seg_Buf[6] = (t >= 10) ? t / 10 % 10 : SEG_OFF;
			Seg_Buf[7] = t % 10;
		}
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Disp_Mode == 0);
	ucLed[1] = (Seg_Disp_Mode == 1);
	ucLed[2] = L3_On;
	ucLed[7] = (Temperature_10x > 300) ? Led_Blink : 0;   /* > 30.0℃：0.1s 闪烁 */
}

void Temp_Proc(void)
{
	if (Temp_Slow_Down < 800) return;        /* ≥750ms，保证每次读到的是完成的转换 */
	Temp_Slow_Down = 0;

	Temperature_10x = (int)(rd_temperature() * 10);
}

/* ============================================================ */
void Timer0_Init(void)          /* 计数器模式：对 P34 脉冲计数 */
{
	AUXR &= 0x7F;
	TMOD &= 0xF0;
	TMOD |= 0x05;
	TL0 = 0x00;
	TH0 = 0x00;
	TF0 = 0;
	TR0 = 1;
}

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

	if (++Time_1s >= 1000)                   /* NE555 1s 闸门 */
	{
		Time_1s = 0;
		TR0 = 0;
		Freq = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
	}

	if (++Blink_Count >= 100)                /* 0.1s 闪烁节拍 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}

	if (L3_Start)                            /* L3 点亮 1s */
	{
		L3_Start = 0;
		L3_Time = 1000;
	}
	if (L3_Time)
	{
		L3_Time--;
		L3_On = 1;
	}
	else
		L3_On = 0;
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
	Temperature_10x = (int)(rd_temperature() * 10);

	Timer0_Init();
	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Temp_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
