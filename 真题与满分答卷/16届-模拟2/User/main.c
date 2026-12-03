/*
 * ============================================================
 *  第十六届蓝桥杯单片机 模拟赛 2 —— 光照触发时间记录
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    时间界面：HH-MM-SS（DS1302，上电 23:59:50）
 *    数据界面：P x.xx U x.xx（光敏电阻 RD1 电压 / 电位器 RB2 电压）
 *    历史界面：A1/A2/A3 + HHMMSS（最近 3 次触发时间，A1 最新；无记录显示 ------）
 *    触发：任意界面下 光敏电压 < RB2 电压 的“瞬间”触发一次采集（持续满足不重复触发），
 *          记录当前时间，立即显示触发界面 CC+HHMMSS 3s，L8 点亮；
 *          3s 内不再触发，3s 后回到原界面
 *    S4 三个界面循环切换（进入历史界面默认 A1）；
 *    S5 历史界面里 A1->A2->A3 循环；S8 历史界面里清除全部记录
 *    L1~L3 界面指示（触发界面显示期间熄灭）
 *
 *  跳线：J5 = KBD（矩阵键盘，用 S4 S5 S8）
 *  资源分配：
 *    定时器1 : 1ms 节拍（扫描、减速、触发界面 3s 计时）
 *    DS1302 / PCF8591 : 100ms 读一次（只在主循环里读）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ds1302.h"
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
unsigned char Data_Slow_Down = 0;          /* 100ms */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 时间界面  1 数据界面  2 历史界面 */
unsigned char Rec_Index = 0;               /* 历史界面：0=A1 1=A2 2=A3 */
idata unsigned char ucRtc[3] = {23, 59, 50};
unsigned char Ad_Light = 0;                /* 光敏 RD1 AD 值 */
unsigned char Ad_Rb2 = 0;                  /* 电位器 RB2 AD 值 */
unsigned int  Volt_Light_100x = 0;         /* 光敏电压 ×100 */
unsigned int  Volt_Rb2_100x = 0;           /* RB2 电压 ×100 */

idata unsigned char Rec[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};   /* Rec[0] 最新 */
unsigned char Rec_Count = 0;               /* 已有记录条数 0~3 */
bit Cond_Old = 0;                          /* 上一次采样时“光敏 < RB2”是否成立（边沿检测） */

bit Trig_Disp = 0;                         /* 1：正在显示触发界面（3s） */
bit Trig_Start = 0;                        /* 主循环置 1 通知中断开始 3s 计时 */
unsigned int Trig_Time = 0;                /* 触发界面剩余时间 ms（只在中断里读写） */

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	if (Trig_Disp) return;                   /* 触发界面显示期间按键无效（照常读键，防止松手后误触发） */

	switch (Key_Down)
	{
	case 4:                                  /* S4：时间 -> 数据 -> 历史 -> 时间 */
		if (++Seg_Disp_Mode >= 3)
			Seg_Disp_Mode = 0;
		Rec_Index = 0;                       /* 每次进入历史界面都从 A1 开始 */
		break;
	case 5:                                  /* S5：历史界面 A1 -> A2 -> A3 -> A1 */
		if (Seg_Disp_Mode == 2)
			Rec_Index = (Rec_Index + 1) % 3;
		break;
	case 8:                                  /* S8：历史界面清除全部记录 */
		if (Seg_Disp_Mode == 2)
			Rec_Count = 0;
		break;
	}
}

/* 从 Seg_Buf[pos] 开始连续显示 时 分 秒（各 2 位，补 0） */
void Seg_Show_Time(unsigned char *t, unsigned char pos)
{
	unsigned char i;

	for (i = 0; i < 3; i++)
	{
		Seg_Buf[pos + 2 * i]     = t[i] / 10;
		Seg_Buf[pos + 2 * i + 1] = t[i] % 10;
	}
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

	if (Trig_Disp)                           /* 触发界面：CC235958（本次触发时间） */
	{
		Seg_Buf[0] = SEG_C;
		Seg_Buf[1] = SEG_C;
		Seg_Show_Time(Rec[0], 2);
		return;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                  /* 时间：23-59-50 */
		Seg_Buf[0] = ucRtc[0] / 10;
		Seg_Buf[1] = ucRtc[0] % 10;
		Seg_Buf[2] = SEG_LINE;
		Seg_Buf[3] = ucRtc[1] / 10;
		Seg_Buf[4] = ucRtc[1] % 10;
		Seg_Buf[5] = SEG_LINE;
		Seg_Buf[6] = ucRtc[2] / 10;
		Seg_Buf[7] = ucRtc[2] % 10;
		break;
	case 1:                                  /* 数据：P1.23U4.56 */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[1] = Volt_Light_100x / 100 % 10;
		Seg_Point[1] = 1;
		Seg_Buf[2] = Volt_Light_100x / 10 % 10;
		Seg_Buf[3] = Volt_Light_100x % 10;
		Seg_Buf[4] = SEG_U;
		Seg_Buf[5] = Volt_Rb2_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = Volt_Rb2_100x / 10 % 10;
		Seg_Buf[7] = Volt_Rb2_100x % 10;
		break;
	case 2:                                  /* 历史：A1235958，该条没有记录时 A1------ */
		Seg_Buf[0] = SEG_A;
		Seg_Buf[1] = Rec_Index + 1;
		if (Rec_Index < Rec_Count)
			Seg_Show_Time(Rec[Rec_Index], 2);
		else
			for (i = 2; i < 8; i++)
				Seg_Buf[i] = SEG_LINE;
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 3; i++)
		ucLed[i] = (!Trig_Disp) && (i == Seg_Disp_Mode);   /* L1~L3 界面指示 */
	ucLed[7] = Trig_Disp;                                   /* L8 触发界面显示期间点亮 */
}

void Data_Proc(void)
{
	bit cond;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Read_Rtc(ucRtc);
	Ad_Light = Ad_Read(AD_LIGHT);            /* 模板 Ad_Read 读两次取后者，两通道不会串值 */
	Ad_Rb2   = Ad_Read(AD_RB2);
	Volt_Light_100x = Ad_Light * 100 / 51;   /* 255 -> 5.00V，先乘后除 */
	Volt_Rb2_100x   = Ad_Rb2 * 100 / 51;

	/* 触发：条件从“不成立”变为“成立”的那一次才算；触发界面 3s 内不再触发 */
	cond = (Ad_Light < Ad_Rb2);
	if (cond && !Cond_Old && !Trig_Disp)
	{
		Rec[2][0] = Rec[1][0]; Rec[2][1] = Rec[1][1]; Rec[2][2] = Rec[1][2];   /* 旧记录后移 */
		Rec[1][0] = Rec[0][0]; Rec[1][1] = Rec[0][1]; Rec[1][2] = Rec[0][2];
		Rec[0][0] = ucRtc[0];  Rec[0][1] = ucRtc[1];  Rec[0][2] = ucRtc[2];    /* 最新的放 A1 */
		if (Rec_Count < 3) Rec_Count++;
		Trig_Start = 1;                      /* 先通知中断装 3s，再置显示标志（顺序不能反） */
		Trig_Disp  = 1;
		Seg_Slow_Down = 100;                 /* 立即刷新显示 */
	}
	Cond_Old = cond;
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

	if (Trig_Start)                          /* 触发界面显示 3s */
	{
		Trig_Start = 0;
		Trig_Time = 3000;
	}
	else if (Trig_Disp)
	{
		if (--Trig_Time == 0)
		{
			Trig_Disp = 0;
			Seg_Slow_Down = 100;             /* 3s 到立即回到原界面 */
		}
	}
}

void main(void)
{
	System_Init();

	Set_Rtc(ucRtc);                          /* 上电时间 23:59:50 */

	Ad_Light = Ad_Read(AD_LIGHT);            /* 上电先采一次：上电时已经满足条件不算一次“触发” */
	Ad_Rb2   = Ad_Read(AD_RB2);
	Cond_Old = (Ad_Light < Ad_Rb2);

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
