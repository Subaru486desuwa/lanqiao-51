/*
 * ============================================================
 *  第十四届蓝桥杯单片机 模拟赛（第二场） —— 温度/电压采集与串口控制（参考满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    - 温度界面：U1 + 温度（1 位小数，DS18B20）
 *      电压界面：U2 + RB2 电压（2 位小数，PCF8591 AIN3）
 *    - 串口 9600 8N1：PC 发 'A' 切到温度界面，发 'B' 切到电压界面（上锁时无效）
 *    - S4 上锁  S5 解锁  S12 发送：把当前界面数据发给 PC（TEMP:27.5℃ / Voltage:1.35V）
 *    - L1 温度界面  L2 电压界面  L3 上锁时 0.1s 闪烁
 *    - 继电器：温度 ≥ 28℃ 吸合；蜂鸣器：电压 > 3.6V 鸣叫
 *
 *  按键（矩阵 J5=KBD）：S4 S5 S12
 *  跳线：J5 = KBD
 *
 *  资源分配：
 *    定时器1 : 1ms 节拍（扫描、减速、闪烁、串口超时断帧）
 *    定时器2 : 串口 1 波特率
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include <stdio.h>
#include <string.h>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "onewire.h"
#include "iic.h"
#include "uart.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;

/* ======================= 减速计数 ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms */
unsigned char Data_Tick = 0;               /* 100ms 计数，5 次读一次温度 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 温度界面  1 电压界面 */
bit Lock_Flag = 0;                         /* 1 = 上锁（串口切换指令无效） */
unsigned int  Temperature_10x = 0;         /* 温度 ×10 */
unsigned int  Voltage_100x = 0;            /* RB2 电压 ×100 */

bit Led_Blink = 0;                         /* 0.1s 翻转一次 */
unsigned char Blink_Count = 0;

/* ======================= 串口接收（超时断帧） ======================= */
idata unsigned char Uart_Buf[16] = {0};
unsigned char Uart_Index = 0;
unsigned char Uart_Tick = 0;               /* 距最后一个字节的时间（ms） */
bit Uart_Rx_Flag = 0;

/* ============================================================ */
/* S12：发送当前界面的数据。℃ 用 GBK 编码 0xA1 0xE6 发送，PC 串口助手（GBK/ANSI）才能正确显示 */
void Uart_Send_Data(void)
{
	ES = 0;                                  /* 发送期间关串口中断，putchar 自己查询 TI */
	if (Seg_Disp_Mode == 0)
		printf("TEMP:%u.%u\xA1\xE6\r\n", Temperature_10x / 10, Temperature_10x % 10);
	else
		printf("Voltage:%u.%u%uV\r\n", Voltage_100x / 100, Voltage_100x / 10 % 10, Voltage_100x % 10);
	ES = 1;
}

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
	case 4:                                  /* 上锁 */
		Lock_Flag = 1;
		break;
	case 5:                                  /* 解锁 */
		Lock_Flag = 0;
		break;
	case 12:                                 /* 发送当前数据（与锁定状态无关） */
		Uart_Send_Data();
		break;
	}
}

void Data_Proc(void)
{
	float t;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Voltage_100x = (unsigned int)Ad_Read(AD_RB2) * 100 / 51;   /* 255 -> 5.00V，先乘后除 */

	if (++Data_Tick >= 5)                    /* 500ms 读一次温度 */
	{
		Data_Tick = 0;
		t = rd_temperature();
		Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;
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

	Seg_Buf[0] = SEG_U;
	if (Seg_Disp_Mode == 0)                  /* 温度界面：U1   27.5 */
	{
		Seg_Buf[1] = 1;
		Seg_Buf[5] = Temperature_10x / 100 % 10;
		Seg_Buf[6] = Temperature_10x / 10 % 10;
		Seg_Point[6] = 1;
		Seg_Buf[7] = Temperature_10x % 10;
	}
	else                                     /* 电压界面：U2   1.35 */
	{
		Seg_Buf[1] = 2;
		Seg_Buf[5] = Voltage_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = Voltage_100x / 10 % 10;
		Seg_Buf[7] = Voltage_100x % 10;
	}
}

void Led_Proc(void)
{
	ucLed[0] = (Seg_Disp_Mode == 0);         /* L1 温度界面 */
	ucLed[1] = (Seg_Disp_Mode == 1);         /* L2 电压界面 */
	ucLed[2] = Lock_Flag ? Led_Blink : 0;    /* L3 上锁时 0.1s 闪烁 */

	Relay(Temperature_10x >= 280);           /* 温度 ≥ 28.0℃ 继电器吸合 */
	Beep(Voltage_100x > 360);                /* 电压 > 3.60V 蜂鸣器鸣叫 */
}

void Uart_Proc(void)
{
	unsigned char len;

	if (Uart_Index == 0) return;
	if (Uart_Tick < 10) return;              /* 10ms 没有新字节 -> 一帧结束 */

	ES = 0;
	len = Uart_Index;
	while (len && (Uart_Buf[len - 1] == '\r' || Uart_Buf[len - 1] == '\n' || Uart_Buf[len - 1] == ' '))
		len--;                               /* 兼容串口助手自动加的回车换行 */

	if (!Lock_Flag && len == 1)              /* 上锁时收到的指令直接丢弃，不会解锁后补执行 */
	{
		if (Uart_Buf[0] == 'A')
			Seg_Disp_Mode = 0;
		else if (Uart_Buf[0] == 'B')
			Seg_Disp_Mode = 1;
	}

	memset(Uart_Buf, 0, sizeof(Uart_Buf));   /* 无论指令对错都清空，避免缓冲区卡死 */
	Uart_Index = 0;
	Uart_Rx_Flag = 0;
	ES = 1;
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

	if (++Blink_Count >= 100)
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}

	if (Uart_Rx_Flag && Uart_Tick < 255) Uart_Tick++;
}

void Uart1_Isr(void) interrupt 4
{
	if (RI)
	{
		RI = 0;
		Uart_Rx_Flag = 1;
		Uart_Tick = 0;
		if (Uart_Index < sizeof(Uart_Buf) - 1)
			Uart_Buf[Uart_Index++] = SBUF;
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
	float t;

	System_Init();                           /* 第一句：关 LED/蜂鸣器/继电器 */

	rd_temperature();                        /* 先启动一次转换，避开上电 85℃ */
	Delay750ms();
	t = rd_temperature();
	Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;
	Voltage_100x = (unsigned int)Ad_Read(AD_RB2) * 100 / 51;

	Timer1_Init();
	Uart1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
		Uart_Proc();
	}
}
