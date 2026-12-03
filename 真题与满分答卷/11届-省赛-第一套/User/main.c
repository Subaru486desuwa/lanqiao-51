/*
 * ============================================================
 *  第十一届蓝桥杯单片机 省赛（第一场）—— 电压监测与计数
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    - PCF8591 AIN3（电位器 RB2）电压测量，界面 "U    3.25"
 *    - 电压参数 Vp：0.00~5.00V，步进 0.50V，界面 "P    2.50"；
 *      退出参数界面时生效，并以 Vp×10（1 字节）存入 EEPROM 地址 0，上电读出
 *    - 计数：电压由“大于 Vp”变为“小于 Vp”时计数 +1，界面 "N      12"
 *    - S12 界面切换（数据 -> 参数 -> 计数）  S13 计数清零（仅计数界面）
 *      S16 Vp+0.5  S17 Vp-0.5（仅参数界面）
 *    - L1 电压 < Vp 持续超过 5s 点亮  L2 计数为奇数点亮
 *      L3 连续 3 次及以上无效按键点亮，出现有效按键后熄灭
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S12 S13 S16 S17）；J13 = IO 模式
 *
 *  资源分配：
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速、5s 计时）
 *    I2C     : PCF8591（AD）+ AT24C02（EEPROM）
 *    （本题不用 NE555，定时器0 空闲，矩阵键盘可以扫描 P34 列 S16~S19）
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
unsigned char Data_Slow_Down = 100;        /* 100ms；初值=周期 -> 上电立即采样 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 数据界面（上电默认） 1 参数界面 2 计数界面 */
unsigned char Ad_Rb2 = 0;                  /* RB2 的 AD 值 0~255 */
unsigned int  Voltage_100x = 0;            /* 电压 ×100 */

unsigned char Vp_10x = 30;                 /* 生效的 Vp ×10（0~50），EEPROM 无效时默认 3.0V */
unsigned char Vp_Set_10x = 30;             /* 参数界面里正在修改的临时值 */
idata unsigned char EEPROM_Buf[1] = {0};

unsigned int  Count = 0;                   /* 计数值，上电为 0 */
bit Volt_Above = 0;                        /* 上一次的状态：1 = 电压 > Vp */
bit Volt_Low = 0;                          /* 当前 电压 < Vp（供中断计时） */
unsigned int  Low_Time = 0;                /* 电压 < Vp 已持续的时间（ms），中断里计时 */
bit Low_5s_Flag = 0;                       /* 持续超过 5s（中断里置位，bit 读写是原子的） */

unsigned char Invalid_Count = 0;           /* 连续无效按键次数 */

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
	case 12:                                 /* S12：界面切换，任何界面都有效 */
		if (Seg_Disp_Mode == 1)              /* 退出参数界面：Vp 生效并存 EEPROM（Vp×10） */
		{
			Vp_10x = Vp_Set_10x;
			EEPROM_Buf[0] = Vp_10x;
			EEPROM_Write(EEPROM_Buf, 0, 1);
		}
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
		if (Seg_Disp_Mode == 1)              /* 进入参数界面：从生效值复制一份来改 */
			Vp_Set_10x = Vp_10x;
		Invalid_Count = 0;
		break;

	case 13:                                 /* S13：计数清零，只在计数界面有效 */
		if (Seg_Disp_Mode == 2)
		{
			Count = 0;
			Invalid_Count = 0;
		}
		else if (Invalid_Count < 255)
			Invalid_Count++;
		break;

	case 16:                                 /* S16：Vp + 0.5V，只在参数界面有效（5.0 后回到 0.0） */
		if (Seg_Disp_Mode == 1)
		{
			Vp_Set_10x = (Vp_Set_10x >= 50) ? 0 : Vp_Set_10x + 5;
			Invalid_Count = 0;
		}
		else if (Invalid_Count < 255)
			Invalid_Count++;
		break;

	case 17:                                 /* S17：Vp - 0.5V，只在参数界面有效（0.0 后回到 5.0） */
		if (Seg_Disp_Mode == 1)
		{
			Vp_Set_10x = (Vp_Set_10x < 5) ? 50 : Vp_Set_10x - 5;
			Invalid_Count = 0;
		}
		else if (Invalid_Count < 255)
			Invalid_Count++;
		break;
	}
}

/* 100ms 采样一次，判断“下降穿越 Vp”计数 */
void Data_Proc(void)
{
	unsigned int vp;

	if (Data_Slow_Down < 100) return;
	Data_Slow_Down = 0;

	Ad_Rb2 = Ad_Read(AD_RB2);
	Voltage_100x = (unsigned int)Ad_Rb2 * 100 / 51;

	vp = (unsigned int)Vp_10x * 10;          /* 统一成 ×100 再比较 */
	if (Voltage_100x > vp)
		Volt_Above = 1;
	else if (Voltage_100x < vp)
	{
		if (Volt_Above && Count < 65535)     /* 由“大于”变为“小于”才计数，等于时保持原状态 */
			Count++;
		Volt_Above = 0;
	}
	Volt_Low = (Voltage_100x < vp);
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
	case 0:                                  /* 数据：U    3.25 */
		Seg_Buf[0]   = SEG_U;
		Seg_Buf[5]   = Voltage_100x / 100 % 10;
		Seg_Point[5] = 1;
		Seg_Buf[6]   = Voltage_100x / 10 % 10;
		Seg_Buf[7]   = Voltage_100x % 10;
		break;
	case 1:                                  /* 参数：P    2.50 */
		Seg_Buf[0]   = SEG_P;
		Seg_Buf[5]   = Vp_Set_10x / 10;
		Seg_Point[5] = 1;
		Seg_Buf[6]   = Vp_Set_10x % 10;
		Seg_Buf[7]   = 0;
		break;
	case 2:                                  /* 计数：N      12（高位熄灭） */
		Seg_Buf[0] = SEG_N;
		Seg_Buf[3] = (Count >= 10000) ? Count / 10000 % 10 : SEG_OFF;
		Seg_Buf[4] = (Count >= 1000)  ? Count / 1000 % 10  : SEG_OFF;
		Seg_Buf[5] = (Count >= 100)   ? Count / 100 % 10   : SEG_OFF;
		Seg_Buf[6] = (Count >= 10)    ? Count / 10 % 10    : SEG_OFF;
		Seg_Buf[7] = Count % 10;
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	ucLed[0] = Low_5s_Flag;                  /* L1：电压 < Vp 持续超过 5s */
	ucLed[1] = (Count % 2 == 1);             /* L2：计数值为奇数 */
	ucLed[2] = (Invalid_Count >= 3);         /* L3：连续 3 次及以上无效按键 */
	for (i = 3; i < 8; i++)
		ucLed[i] = 0;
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
	if (Data_Slow_Down < 255) Data_Slow_Down++;

	/* 电压 < Vp 的持续时间：条件不满足立即清零 */
	if (Volt_Low)
	{
		if (Low_Time <= 5000) Low_Time++;
	}
	else
		Low_Time = 0;
	Low_5s_Flag = (Low_Time > 5000);

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);
}

void main(void)
{
	System_Init();                          /* 1. 第一句：关 LED/蜂鸣器/继电器 */

	EEPROM_Read(EEPROM_Buf, 0, 1);          /* 2. 读出 Vp×10，合法（0~50 且为 5 的倍数）才采用 */
	if (EEPROM_Buf[0] <= 50 && EEPROM_Buf[0] % 5 == 0)
		Vp_10x = EEPROM_Buf[0];
	Vp_Set_10x = Vp_10x;

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
