/*
 * ============================================================
 *  第十五届蓝桥杯单片机 模拟赛 4 —— 频率测量、温度控制与 DAC 输出
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    信号界面：P + 频率(Hz)
 *    温度界面：C + 温度(1 位小数)
 *    参数界面：U + 温度参数(20~35℃，默认 25)，S8 减 1 / S9 加 1，循环调整
 *    S4 三个界面循环切换
 *    继电器：温度 ≥ 温度参数时吸合，否则断开
 *    DAC  ：频率 ≤200Hz 输出 0.5V，≥2000Hz 输出 4.5V，之间线性变化
 *    L1 信号界面 / L2 温度界面 / L8 温度 ≥30℃ 时 0.1s 间隔闪烁
 *
 *  跳线：J5 = KBD（矩阵键盘，用 S4 S8 S9），J13 短接 P34-SIGNAL
 *  资源分配：
 *    定时器0 : 计数器模式，对 P34（NE555）脉冲计数
 *    定时器1 : 1ms 节拍（扫描、减速、1s 闸门、闪烁）
 *    DS18B20 : 800ms 读一次；PCF8591 DAC：100ms 刷新一次（均在主循环）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "onewire.h"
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
unsigned char Dac_Slow_Down = 0;           /* 100ms */
unsigned int  Temp_Slow_Down = 0;          /* 800ms */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 信号界面  1 温度界面  2 参数界面 */
unsigned int  Freq = 0;                    /* 频率 Hz（中断里每 1s 更新） */
unsigned int  Time_1s = 0;                 /* 1s 闸门计时 */
int           Temperature_10x = 0;         /* 温度 ×10 */
unsigned char Temp_Param = 25;             /* 温度参数 20~35 */
unsigned int  Dac_Voltage_100x = 50;       /* DAC 输出电压 ×100（0.50~4.50V） */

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
	case 4:                                  /* S4：信号 -> 温度 -> 参数 -> 信号 */
		if (++Seg_Disp_Mode >= 3)
			Seg_Disp_Mode = 0;
		break;
	case 8:                                  /* S8：参数 -1，20 再减回到 35 */
		if (Seg_Disp_Mode == 2)
		{
			if (Temp_Param > 20) Temp_Param--;
			else                 Temp_Param = 35;
		}
		break;
	case 9:                                  /* S9：参数 +1，35 再加回到 20 */
		if (Seg_Disp_Mode == 2)
		{
			if (Temp_Param < 35) Temp_Param++;
			else                 Temp_Param = 20;
		}
		break;
	}
}

/* 把 val 右对齐显示在 Seg_Buf[first..7]，高位熄灭（最低位永远显示） */
void Seg_Show_Num(unsigned int val, unsigned char first)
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
	int t;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                  /* 信号界面：P   12345 */
		Seg_Buf[0] = SEG_P;
		Seg_Show_Num(Freq, 3);
		break;
	case 1:                                  /* 温度界面：C    25.6 */
		Seg_Buf[0] = SEG_C;
		t = Temperature_10x;
		if (t < 0) t = 0;                    /* 题目只考虑室温 */
		Seg_Buf[5] = (t >= 100) ? t / 100 % 10 : SEG_OFF;
		Seg_Buf[6] = t / 10 % 10;
		Seg_Point[6] = 1;
		Seg_Buf[7] = t % 10;
		break;
	case 2:                                  /* 参数界面：U      25 */
		Seg_Buf[0] = SEG_U;
		Seg_Buf[6] = Temp_Param / 10;
		Seg_Buf[7] = Temp_Param % 10;
		break;
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Disp_Mode == 0);
	ucLed[1] = (Seg_Disp_Mode == 1);
	ucLed[7] = (Temperature_10x >= 300) ? Led_Blink : 0;   /* ≥30.0℃：0.1s 闪烁 */

	Relay(Temperature_10x >= Temp_Param * 10);            /* 温度 ≥ 参数：继电器吸合 */
}

void Temp_Proc(void)
{
	if (Temp_Slow_Down < 800) return;
	Temp_Slow_Down = 0;

	Temperature_10x = (int)(rd_temperature() * 10);
}

/*
 * 频率 -> DAC 电压（两点式）：
 *   f ≤ 200Hz  : 0.50V
 *   f ≥ 2000Hz : 4.50V
 *   之间       : V = 0.5 + (f - 200) × 4 / 1800
 * 用 ×100 的整数计算：V100 = 50 + (f - 200) × 400 / 1800，先乘后除，用 long 防溢出
 */
void Dac_Proc(void)
{
	unsigned int f;

	if (Dac_Slow_Down < 100) return;
	Dac_Slow_Down = 0;

	f = Freq;
	if (f <= 200)
		Dac_Voltage_100x = 50;
	else if (f >= 2000)
		Dac_Voltage_100x = 450;
	else
		Dac_Voltage_100x = 50 + (unsigned int)((unsigned long)(f - 200) * 400 / 1800);

	Da_Write((unsigned char)((unsigned long)Dac_Voltage_100x * 51 / 100));   /* 5V 对应 255 */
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
	Dac_Slow_Down++;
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
		Dac_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
