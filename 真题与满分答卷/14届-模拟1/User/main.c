/*
 * ============================================================
 *  第十四届蓝桥杯单片机 模拟赛 —— 超声波测距（串口上报）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *  （题面根据原练习代码与公开资料还原，细节可能与原题不同）
 *
 *  功能概述：
 *    超声波测距；数码管 2 个界面：U1 距离（cm）/ U2 距离参数（cm）
 *    S4 切换界面；S8 在距离界面把当前距离设为距离参数；S12/S16 在参数界面 ±10cm；
 *    S9 通过串口发送当前距离 "Distance:xxxcm\r\n"
 *    LED：L1 距离界面、L2 参数界面；距离 > 距离参数 时 L3 以 0.2s 为间隔闪烁
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S4 S8 S9 S12 S16），J13 = IO 模式
 *  资源分配：
 *    定时器1 : 1ms 系统节拍（数码管/LED 扫描、减速、闪烁）
 *    定时器2 : 串口 1 波特率 9600
 *    PCA     : 超声波回波计时
 *    （本题不用 NE555，定时器0 空闲，矩阵键盘可以扫描 P34 列）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include <stdio.h>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ultrasound.h"
#include "uart.h"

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
unsigned char Ut_Slow_Down  = 0;           /* 200ms 测一次距离 */

/* ======================= 业务数据 ======================= */
bit Seg_Disp_Mode = 0;                     /* 0 距离界面 U1  1 参数界面 U2 */
unsigned int Distance = 0;                 /* cm，无回波时为 999 */
unsigned int Dist_Set = 30;                /* 距离参数 cm：0~999，默认 30 */
bit Uart_Send_Flag = 0;                    /* S9 按下后置 1，由 Uart_Proc 发送 */

bit Led_Blink = 0;                         /* 0.2s 翻转一次 */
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
	case 4:                                     /* S4：距离界面 <-> 参数界面 */
		Seg_Disp_Mode = !Seg_Disp_Mode;
		break;
	case 8:                                     /* S8：距离界面下，把当前距离设为距离参数 */
		if (Seg_Disp_Mode == 0)
			Dist_Set = Distance;
		break;
	case 12:                                    /* S12：参数界面 +10，上限 999 */
		if (Seg_Disp_Mode == 1)
			Dist_Set = (Dist_Set <= 989) ? Dist_Set + 10 : 999;
		break;
	case 16:                                    /* S16：参数界面 -10，下限 0 */
		if (Seg_Disp_Mode == 1)
			Dist_Set = (Dist_Set >= 10) ? Dist_Set - 10 : 0;
		break;
	case 9:                                     /* S9：串口发送当前距离（任意界面） */
		Uart_Send_Flag = 1;
		break;
	}
}

/* 200ms 测一次距离（PCA 计时，阻塞最长约 65ms） */
void Ut_Proc(void)
{
	if (Ut_Slow_Down < 200) return;
	Ut_Slow_Down = 0;

	Distance = Ut_Wave_Data();
	if (Distance > 999)                         /* 数码管只有 3 位，超量程按 999 处理 */
		Distance = 999;
}

void Uart_Proc(void)
{
	if (!Uart_Send_Flag) return;
	Uart_Send_Flag = 0;

	printf("Distance:%ucm\r\n", Distance);     /* Keil：unsigned int 用 %u */
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int num;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	Seg_Buf[0] = SEG_U;
	Seg_Buf[1] = Seg_Disp_Mode ? 2 : 1;        /* U1 距离 / U2 参数 */
	num = Seg_Disp_Mode ? Dist_Set : Distance;
	Seg_Buf[5] = (num >= 100) ? num / 100 % 10 : SEG_OFF;     /* 高位熄灭 */
	Seg_Buf[6] = (num >= 10) ? num / 10 % 10 : SEG_OFF;
	Seg_Buf[7] = num % 10;
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Disp_Mode == 0);            /* L1：距离界面 */
	ucLed[1] = (Seg_Disp_Mode == 1);            /* L2：参数界面 */
	ucLed[2] = (Distance > Dist_Set) ? Led_Blink : 0;   /* L3：距离 > 参数 时 0.2s 闪烁 */
}

/* ============================================================ */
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
	Ut_Slow_Down++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Blink_Count >= 200)                   /* 0.2s 翻转 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

void main(void)
{
	System_Init();                              /* 关 LED/蜂鸣器/继电器 */

	Uart1_Init();
	ES = 0;                                     /* 本题只发送：关串口中断，putchar 查询 TI 发送 */
	Ut_Slow_Down = 200;                         /* 主循环第一圈就测距 */

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Ut_Proc();
		Seg_Proc();
		Led_Proc();
		Uart_Proc();
	}
}
