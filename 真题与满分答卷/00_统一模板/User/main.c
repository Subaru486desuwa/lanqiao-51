/*
 * ============================================================
 *  蓝桥杯单片机 满分答卷统一模板（基于米醋 V4T 整理）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  资源分配（全部真题通用，不要改）：
 *    定时器0 : 计数器模式，P34 接 NE555 测频（J13 短接 P34-SIGNAL）
 *    定时器1 : 1ms 系统节拍中断（数码管/LED 扫描、减速、计时、闸门）
 *    定时器2 : 串口 1 波特率
 *    PCA     : 超声波回波计时
 *
 *  主循环“任务 + 减速”结构：每个 xxx_Proc 自己判断时间到没到。
 *  本文件演示所有模块的用法，做题时删掉不需要的部分。
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include <stdio.h>
#include <string.h>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "ds1302.h"
#include "onewire.h"
#include "iic.h"
#include "ultrasound.h"
#include "uart.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;
unsigned int  Key_Press_Time = 0;          /* 当前按键已按住的时间（ms），长按判断用 */

/* ======================= 减速计数（在 1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned int  Data_Slow_Down = 0;          /* 采集周期 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 时间 1 温度 2 电压 3 距离 4 频率 */
idata unsigned char ucRtc[3] = {23, 59, 50};
unsigned int  Temperature_10x = 0;         /* 温度 ×10 */
unsigned char Ad_Rb2 = 0;                  /* 0~255 */
unsigned int  Voltage_100x = 0;            /* 电压 ×100 */
unsigned int  Distance = 0;                /* cm */
unsigned int  Freq = 0;                    /* Hz */
unsigned int  Time_1s = 0;                 /* 1s 闸门计时 */

unsigned char Param = 30;                  /* 示例参数（掉电保存） */
idata unsigned char EEPROM_Buf[1] = {0};
bit Led_Blink = 0;                         /* 0.1s 翻转一次，LED 闪烁用 */
unsigned char Blink_Count = 0;

/* ======================= 串口接收（超时断帧） ======================= */
idata unsigned char Uart_Buf[16] = {0};
unsigned char Uart_Index = 0;
unsigned char Uart_Tick = 0;               /* 距最后一个字节的时间（ms） */
bit Uart_Rx_Flag = 0;

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);   /* 按下沿：值为刚按下的键号 */
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);  /* 松开沿：值为刚松开的键号 */
	Key_Old  = Key_Val;

	if (Key_Down)                                /* 按下时清零计时，按住期间在中断里累加 */
		Key_Press_Time = 0;

	switch (Key_Down)
	{
	case 4:                                      /* S4：切换界面 */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 5;
		break;
	case 8:                                      /* S8：参数 + */
		if (Param < 99) Param++;
		break;
	case 9:                                      /* S9：参数 - */
		if (Param > 0) Param--;
		break;
	}

	/* 长短按示例（松开时判断）：S12 按住 ≥1s 松开 = 长按，否则短按 */
	if (Key_Up == 12)
	{
		if (Key_Press_Time >= 1000)
			Param = 30;                          /* 长按：恢复默认 */
		else
		{
			ES = 0;                              /* 串口中断不清 TI，发送期间关掉，由 putchar 查询 TI */
			printf("Param=%bu\r\n", Param);      /* 短按：串口打印 */
			ES = 1;
		}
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

	switch (Seg_Disp_Mode)
	{
	case 0:                                      /* 时间 HH-MM-SS */
		Seg_Buf[0] = ucRtc[0] / 10;
		Seg_Buf[1] = ucRtc[0] % 10;
		Seg_Buf[2] = SEG_LINE;
		Seg_Buf[3] = ucRtc[1] / 10;
		Seg_Buf[4] = ucRtc[1] % 10;
		Seg_Buf[5] = SEG_LINE;
		Seg_Buf[6] = ucRtc[2] / 10;
		Seg_Buf[7] = ucRtc[2] % 10;
		break;
	case 1:                                      /* 温度 C    25.6 */
		Seg_Buf[0] = SEG_C;
		Seg_Buf[5] = Temperature_10x / 100 % 10;
		Seg_Buf[6] = Temperature_10x / 10 % 10;
		Seg_Point[6] = 1;
		Seg_Buf[7] = Temperature_10x % 10;
		break;
	case 2:                                      /* 电压 U    3.25 */
		Seg_Buf[0] = SEG_U;
		Seg_Buf[5] = Voltage_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6] = Voltage_100x / 10 % 10;
		Seg_Buf[7] = Voltage_100x % 10;
		break;
	case 3:                                      /* 距离 L     123（高位熄灭） */
		Seg_Buf[0] = SEG_L;
		Seg_Buf[5] = (Distance >= 100) ? Distance / 100 % 10 : SEG_OFF;
		Seg_Buf[6] = (Distance >= 10) ? Distance / 10 % 10 : SEG_OFF;
		Seg_Buf[7] = Distance % 10;
		break;
	case 4:                                      /* 频率 F   12345（高位熄灭） */
		Seg_Buf[0] = SEG_F;
		Seg_Buf[3] = (Freq >= 10000) ? Freq / 10000 % 10 : SEG_OFF;
		Seg_Buf[4] = (Freq >= 1000) ? Freq / 1000 % 10 : SEG_OFF;
		Seg_Buf[5] = (Freq >= 100) ? Freq / 100 % 10 : SEG_OFF;
		Seg_Buf[6] = (Freq >= 10) ? Freq / 10 % 10 : SEG_OFF;
		Seg_Buf[7] = Freq % 10;
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 5; i++)
		ucLed[i] = (i == Seg_Disp_Mode);         /* L1~L5 指示当前界面 */
	ucLed[7] = (Temperature_10x > Param * 10) ? Led_Blink : 0;   /* 超参数 L8 闪烁 */

	Relay(Distance < 20);                        /* 示例：距离 < 20cm 继电器吸合 */
}

void Data_Proc(void)
{
	if (Data_Slow_Down < 200) return;
	Data_Slow_Down = 0;

	Read_Rtc(ucRtc);
	Temperature_10x = rd_temperature() * 10;
	Ad_Rb2 = Ad_Read(AD_RB2);
	Voltage_100x = Ad_Rb2 * 100 / 51;            /* 255 -> 5.00V，注意先乘后除 */
	Da_Write(Ad_Rb2);
	Distance = Ut_Wave_Data();
}

void Uart_Proc(void)
{
	unsigned char x;

	if (Uart_Index == 0) return;
	if (Uart_Tick < 10) return;                  /* 10ms 没有新字节 -> 一帧结束 */

	ES = 0;
	if (sscanf((char *)Uart_Buf, "P%bu", &x) == 1)   /* 收到 "P35" -> Param = 35 */
	{
		Param = x;
		printf("OK\r\n");
	}
	else
		printf("ERROR\r\n");
	memset(Uart_Buf, 0, sizeof(Uart_Buf));
	Uart_Index = 0;
	Uart_Rx_Flag = 0;
	ES = 1;
}

/* 参数变化时才写 EEPROM（不要每次循环都写） */
void Param_Save(void)
{
	static unsigned char Param_Old = 0xff;

	if (Param == Param_Old) return;
	Param_Old = Param;
	EEPROM_Buf[0] = Param;
	EEPROM_Write(EEPROM_Buf, 0, 1);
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

	/* 数码管 + LED 扫描（只在这里调用 Seg_Disp/Led_Disp） */
	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	/* NE555 1s 闸门 */
	if (++Time_1s >= 1000)
	{
		Time_1s = 0;
		TR0 = 0;
		Freq = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
	}

	/* 0.1s 闪烁节拍 */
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

void Delay750ms(void)           /* @12.000MHz，STC-ISP 生成 */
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
	System_Init();                          /* 1. 第一句：关 LED/蜂鸣器/继电器 */

	EEPROM_Read(EEPROM_Buf, 0, 1);          /* 2. 读掉电保存的参数，并做合法性判断 */
	if (EEPROM_Buf[0] <= 99)
		Param = EEPROM_Buf[0];

	Set_Rtc(ucRtc);                         /* 3. 题目要求的初始时间 */

	rd_temperature();                       /* 4. 先启动一次转换，避开上电 85℃ */
	Delay750ms();

	Timer0_Init();
	Timer1_Init();
	Uart1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
		Uart_Proc();
		Param_Save();
	}
}
