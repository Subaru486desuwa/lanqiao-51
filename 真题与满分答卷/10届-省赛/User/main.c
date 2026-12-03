/*
 * ============================================================
 *  第十届蓝桥杯单片机 省赛 —— 频率与电压测量（NE555 + PCF8591 AD/DA）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    - NE555 频率测量（P34 计数，1s 闸门），界面 "F     12345"
 *    - PCF8591 AIN3（电位器 RB2）电压测量，界面 "U    3.25"
 *    - DAC 两种输出模式：固定 2.00V / 跟随 RB2 电压
 *    - S4 界面切换  S5 DAC 模式切换  S6 LED 指示开/关  S7 数码管显示开/关
 *    - L1 电压界面  L2 频率界面  L3 电压区间  L4 频率区间  L5 DAC 跟随模式
 *
 *  跳线：J5 = BTN（独立按键）；J13 = IO 模式，并短接 P34 与 SIGNAL（NE555 输出）
 *
 *  资源分配：
 *    定时器0 : 计数器模式，对 P34 上的 NE555 脉冲计数
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速、1s 频率闸门）
 *    I2C     : PCF8591（AD 读 RB2、DA 输出）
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
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0;

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down  = 0;          /* 10ms  */
unsigned char Seg_Slow_Down  = 0;          /* 100ms */
unsigned char Data_Slow_Down = 100;        /* 100ms，初值=周期 -> 上电第一圈就采样并输出 DAC */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 电压显示界面（上电默认） 1 频率显示界面 */
unsigned char Dac_Mode = 0;                /* 0 固定输出 2.00V（上电默认） 1 跟随 RB2 电压 */
bit Led_Enable = 1;                        /* LED 指示功能：1 开启 0 关闭（L1~L8 全灭） */
bit Seg_Enable = 1;                        /* 数码管显示功能：1 开启 0 关闭（全部熄灭） */

unsigned char Ad_Rb2 = 0;                  /* RB2 的 AD 值 0~255 */
unsigned int  Voltage_100x = 0;            /* RB2 电压 ×100，0~500 */
unsigned int  Freq = 0;                    /* NE555 频率（Hz），每 1s 在中断里更新 */
unsigned int  Time_1s = 0;                 /* 1s 闸门计时 */

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	switch (Key_Down)
	{
	case 4:                                  /* S4：电压界面 <-> 频率界面 */
		Seg_Disp_Mode ^= 1;
		break;
	case 5:                                  /* S5：DAC 输出模式 固定2V <-> 跟随RB2 */
		Dac_Mode ^= 1;
		break;
	case 6:                                  /* S6：LED 指示功能 开/关 */
		Led_Enable = !Led_Enable;
		break;
	case 7:                                  /* S7：数码管显示功能 开/关 */
		Seg_Enable = !Seg_Enable;
		break;
	}
}

/* 100ms 采集一次 RB2，并按模式刷新 DAC（DAC 与显示/LED 开关无关，始终输出） */
void Data_Proc(void)
{
	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Ad_Rb2 = Ad_Read(AD_RB2);
	Voltage_100x = (unsigned int)Ad_Rb2 * 100 / 51;     /* 255 -> 500（5.00V），先乘后除 */

	if (Dac_Mode == 0)
		Da_Write(102);                       /* 2.00V = 2 × 51 */
	else
		Da_Write(Ad_Rb2);                    /* 跟随：AD 值原样送 DAC，输出电压 = RB2 电压 */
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
	if (!Seg_Enable)                         /* 数码管关闭：全部熄灭 */
		return;

	if (Seg_Disp_Mode == 0)                  /* 电压：U    3.25 */
	{
		Seg_Buf[0]   = SEG_U;
		Seg_Buf[5]   = Voltage_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6]   = Voltage_100x / 10 % 10;
		Seg_Buf[7]   = Voltage_100x % 10;
	}
	else                                     /* 频率：F   12345（高位熄灭） */
	{
		Seg_Buf[0] = SEG_F;
		Seg_Buf[3] = (Freq >= 10000) ? Freq / 10000 % 10 : SEG_OFF;
		Seg_Buf[4] = (Freq >= 1000)  ? Freq / 1000 % 10  : SEG_OFF;
		Seg_Buf[5] = (Freq >= 100)   ? Freq / 100 % 10   : SEG_OFF;
		Seg_Buf[6] = (Freq >= 10)    ? Freq / 10 % 10    : SEG_OFF;
		Seg_Buf[7] = Freq % 10;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	if (!Led_Enable)                         /* LED 指示关闭：L1~L8 全灭 */
	{
		for (i = 0; i < 8; i++)
			ucLed[i] = 0;
		return;
	}

	ucLed[0] = (Seg_Disp_Mode == 0);         /* L1：电压测量界面 */
	ucLed[1] = (Seg_Disp_Mode == 1);         /* L2：频率测量界面 */

	/* L3：U<1.5 灭；1.5<=U<2.5 亮；2.5<=U<3.5 灭；U>=3.5 亮 */
	ucLed[2] = ((Voltage_100x >= 150 && Voltage_100x < 250) || Voltage_100x >= 350);

	/* L4：F<1k 灭；1k<=F<5k 亮；5k<=F<10k 灭；F>=10k 亮 */
	ucLed[3] = ((Freq >= 1000 && Freq < 5000) || Freq >= 10000);

	ucLed[4] = (Dac_Mode == 1);              /* L5：DAC 跟随模式亮，固定 2V 灭 */

	ucLed[5] = 0;
	ucLed[6] = 0;
	ucLed[7] = 0;
}

/* ============================================================ */
void Timer0_Init(void)          /* 计数器模式：对 P34 脉冲计数 */
{
	AUXR &= 0x7F;
	TMOD &= 0xF0;
	TMOD |= 0x05;               /* T0：16 位，C/T=1 计数 */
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
	if (Data_Slow_Down < 255) Data_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	/* NE555 1s 闸门：1s 内的脉冲个数就是频率 */
	if (++Time_1s >= 1000)
	{
		Time_1s = 0;
		TR0 = 0;
		Freq = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
	}
}

void main(void)
{
	System_Init();              /* 第一句：关 LED/蜂鸣器/继电器 */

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
