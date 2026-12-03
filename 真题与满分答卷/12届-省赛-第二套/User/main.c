/*
 * ============================================================
 *  第十二届蓝桥杯单片机 省赛（第二场）—— 频率、周期与电压测量
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    NE555 测频率（F）并换算周期（n，单位 us）；PCF8591 测通道 1（光敏 AIN1）
 *    和通道 3（电位器 RB2 AIN3）电压（U-1 / U-3，X.XX V）。
 *    S4 界面切换（频率 -> 周期 -> 电压），S5 电压界面下切换通道 1/3，
 *    S6 缓存通道 3 电压，S7 短按缓存频率、长按超过 1s 打开/关闭 LED 指示功能。
 *    L1：通道 3 电压 > 缓存电压；L2：频率 > 缓存频率；L3/L4/L5：频率/周期/电压界面。
 *
 *  跳线：J5 = BTN（独立按键 S4~S7），J13 短接 P34-SIGNAL（NE555 -> 定时器 0）
 *  资源分配：
 *    定时器0 : 计数器模式，对 P34 的 NE555 脉冲计数
 *    定时器1 : 1ms 节拍（扫描、减速、1s 测频闸门、长按计时）
 *    定时器2、PCA : 本题未用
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
unsigned int  Key_Press_Time = 0;          /* 按住时间（ms），S7 长短按判断 */

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down  = 0;          /* 10ms  */
unsigned char Seg_Slow_Down  = 0;          /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms 采集一次 AD、换算周期 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 频率 1 周期 2 电压 */
bit Volt_Channel = 0;                      /* 0 = 通道 1（光敏），1 = 通道 3（RB2） */
bit Led_Enable = 1;                        /* LED 指示功能：1 打开 0 关闭 */

unsigned int  Freq_Isr = 0;                /* 中断里每 1s 更新的频率（Hz） */
unsigned int  Time_1s = 0;                 /* 1s 闸门计时 */
unsigned int  Freq = 0;                    /* 主循环用的频率副本 */
unsigned int  Freq_Save = 0;               /* S7 缓存的频率 */
unsigned long Period = 0;                  /* 周期（us） */

unsigned int  Volt_Light_100x = 0;         /* 通道 1 电压 ×100 */
unsigned int  Volt_Rb2_100x = 0;           /* 通道 3 电压 ×100 */
unsigned int  Volt_Rb2_Save_100x = 0;      /* S6 缓存的通道 3 电压 ×100 */

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	if (Key_Down)
		Key_Press_Time = 0;

	switch (Key_Down)
	{
	case 4:                                         /* S4：频率 -> 周期 -> 电压 -> 频率 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		if (Seg_Disp_Mode == 2)
			Volt_Channel = 0;                       /* 进入电压界面默认显示通道 1 */
		break;
	case 5:                                         /* S5：电压界面下切换通道 1/3 */
		if (Seg_Disp_Mode == 2)
			Volt_Channel = !Volt_Channel;
		break;
	case 6:                                         /* S6：缓存通道 3 当前电压 */
		Volt_Rb2_Save_100x = Volt_Rb2_100x;
		break;
	}

	/* S7：松开时判断长短按，避免长按时先误触发一次“缓存频率” */
	if (Key_Up == 7)
	{
		if (Key_Press_Time >= 1000)
			Led_Enable = !Led_Enable;               /* 长按 > 1s：LED 指示功能开/关 */
		else
			Freq_Save = Freq;                       /* 短按：缓存当前频率 */
	}
}

/* 100ms：取频率副本、换算周期、读两路 AD */
void Data_Proc(void)
{
	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	EA = 0;                                         /* 16 位变量被中断改写，关中断取副本 */
	Freq = Freq_Isr;
	EA = 1;

	if (Freq)
		Period = 1000000UL / Freq;                  /* T(us) = 10^6 / f，f = 0 时不除 */
	else
		Period = 0;

	Volt_Light_100x = Ad_Read(AD_LIGHT) * 100 / 51; /* 255 -> 500（5.00V） */
	Volt_Rb2_100x   = Ad_Read(AD_RB2) * 100 / 51;
}

/* 从第 8 位（下标 7）往左写数字，高位 0 熄灭，最多写到下标 first */
void Seg_Fill_Num(unsigned long num, unsigned char first)
{
	unsigned char i;

	for (i = 7; ; i--)
	{
		Seg_Buf[i] = num % 10;
		num /= 10;
		if (num == 0 || i == first)
			break;
	}
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int volt;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                         /* F   12500 */
		Seg_Buf[0] = SEG_F;
		Seg_Fill_Num(Freq, 1);
		break;
	case 1:                                         /* n      80 */
		Seg_Buf[0] = SEG_n;
		Seg_Fill_Num(Period, 1);
		break;
	case 2:                                         /* U-1  3.25 */
		volt = Volt_Channel ? Volt_Rb2_100x : Volt_Light_100x;
		Seg_Buf[0] = SEG_U;
		Seg_Buf[1] = SEG_LINE;
		Seg_Buf[2] = Volt_Channel ? 3 : 1;
		Seg_Buf[5] = volt / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = volt / 10 % 10;
		Seg_Buf[7] = volt % 10;
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	if (Led_Enable)
	{
		ucLed[0] = (Volt_Rb2_100x > Volt_Rb2_Save_100x);   /* L1 */
		ucLed[1] = (Freq > Freq_Save);                     /* L2 */
		ucLed[2] = (Seg_Disp_Mode == 0);                   /* L3 频率界面 */
		ucLed[3] = (Seg_Disp_Mode == 1);                   /* L4 周期界面 */
		ucLed[4] = (Seg_Disp_Mode == 2);                   /* L5 电压界面 */
	}
	else
	{
		for (i = 0; i < 8; i++)                            /* 指示功能关闭：全部熄灭 */
			ucLed[i] = 0;
	}
}

/* ============================================================ */
void Timer0_Init(void)          /* 计数器模式：对 P34 脉冲计数 */
{
	AUXR &= 0x7F;
	TMOD &= 0xF0;
	TMOD |= 0x05;               /* T0：16 位不自动重装，C/T=1 计数 */
	TL0 = 0x00;
	TH0 = 0x00;
	TF0 = 0;
	TR0 = 1;
}

void Timer1_Init(void)          /* 1 毫秒@12.000MHz */
{
	AUXR &= 0xBF;               /* 12T */
	TMOD &= 0x0F;               /* 模式 0：16 位自动重装 */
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
	if (Key_Old && Key_Press_Time < 60000) Key_Press_Time++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	/* NE555 1s 闸门 */
	if (++Time_1s >= 1000)
	{
		Time_1s = 0;
		TR0 = 0;
		Freq_Isr = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
	}
}

void main(void)
{
	System_Init();                  /* 第一句：关 LED/蜂鸣器/继电器 */

	Timer0_Init();
	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
