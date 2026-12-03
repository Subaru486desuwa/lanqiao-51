/*
 * ============================================================
 *  第十届蓝桥杯单片机 国赛 —— 温度与距离测量（参数变更计数 + 串口查询）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    - DS18B20 测温（2 位小数）、超声波测距（cm），参数：温度参数、距离参数
 *    - 数据界面：温度 C / 距离 L / 参数变更次数 N；参数界面：P 1 温度参数 / P 2 距离参数
 *    - S12 短按：界面内切换   长按 >1s：变更次数清零
 *    - S13 短按：数据/参数界面切换（退出参数界面时参数生效，有变化则变更次数 +1）
 *              长按 >1s：DAC 输出功能 开/关
 *    - S16 参数减（温度 -2 / 距离 -5）  S17 参数加（温度 +2 / 距离 +5）
 *    - DAC：开启时 距离<=距离参数 输出 2V，否则 4V；关闭时输出 0.4V
 *    - L1 温度>温度参数  L2 距离<距离参数  L3 DAC 输出功能开启
 *    - 变更次数掉电保存（EEPROM 地址 0、1，高字节在前）
 *    - 串口 4800bps：ST -> $距离,温度  PARA -> #距离参数,温度参数  其他 -> ERROR
 *
 *  跳线：J5 = KBD（矩阵键盘，用到 S12 S13 S16 S17）；J13 = IO 模式
 *
 *  资源分配：
 *    定时器1 : 1ms 节拍（数码管/LED 扫描、减速、长按计时、串口断帧）
 *    定时器2 : 串口 1 波特率（4800bps）
 *    PCA     : 超声波回波计时
 *    （本题不用 NE555，定时器0 空闲，矩阵键盘可以扫描 P34 列 S16~S19）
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
#include "ultrasound.h"
#include "uart.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;
unsigned int  Key_Press_Time = 0;          /* 当前按键按住时间（ms） */
bit Long_Flag = 0;                         /* 本次按下已触发过长按 -> 松开时不再执行短按 */

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down  = 0;          /* 10ms  */
unsigned char Seg_Slow_Down  = 0;          /* 100ms */
unsigned int  Temp_Slow_Down = 500;        /* 500ms 测温；初值=周期 -> 上电立即读一次 */
unsigned char Dist_Slow_Down = 200;        /* 200ms 测距 + 刷新 DAC */

/* ======================= 界面 ======================= */
unsigned char Seg_Mode = 0;                /* 0 数据界面 1 参数界面 */
unsigned char Data_Index = 0;              /* 数据界面：0 温度 1 距离 2 变更次数 */
unsigned char Param_Index = 0;             /* 参数界面：0 温度参数 1 距离参数 */

/* ======================= 业务数据 ======================= */
unsigned int  Temp_100x = 0;               /* 温度 ×100（保留两位小数） */
unsigned int  Distance = 0;                /* 距离 cm（无回波时为 999） */

unsigned char Temp_Param = 30;             /* 生效的温度参数（默认 30） */
unsigned char Dist_Param = 35;             /* 生效的距离参数（默认 35） */
unsigned char Temp_Param_Set = 30;         /* 参数界面里正在修改的临时值 */
unsigned char Dist_Param_Set = 35;

unsigned int  Change_Count = 0;            /* 参数变更次数（掉电保存） */
bit Count_Save_Flag = 0;                   /* 变更次数改变 -> 主循环里写一次 EEPROM */
bit Dac_Enable = 1;                        /* DAC 输出功能：1 开启（上电默认） 0 关闭 */
idata unsigned char EEPROM_Buf[2] = {0, 0};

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
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	if (Key_Down)
	{
		Key_Press_Time = 0;
		Long_Flag = 0;
	}

	/* ---------- 长按：按住满 1s 立即触发（只触发一次） ---------- */
	if (Key_Old == 12 && Key_Press_Time >= 1000 && !Long_Flag)
	{
		Long_Flag = 1;
		Change_Count = 0;                    /* S12 长按：变更次数清零并保存 */
		Count_Save_Flag = 1;
	}
	if (Key_Old == 13 && Key_Press_Time >= 1000 && !Long_Flag)
	{
		Long_Flag = 1;
		Dac_Enable = !Dac_Enable;            /* S13 长按：DAC 输出功能开/关 */
	}

	/* ---------- 短按：松开时执行（长按过的不执行） ---------- */
	if (Key_Up == 12 && !Long_Flag)          /* S12：界面内切换 */
	{
		if (Seg_Mode == 0)
			Data_Index = (Data_Index + 1) % 3;   /* 温度 -> 距离 -> 变更次数 -> 温度 */
		else
			Param_Index ^= 1;                    /* 温度参数 <-> 距离参数 */
	}

	if (Key_Up == 13 && !Long_Flag)          /* S13：数据界面 <-> 参数界面 */
	{
		if (Seg_Mode == 0)                   /* 进入参数界面：从生效值复制一份来改 */
		{
			Temp_Param_Set = Temp_Param;
			Dist_Param_Set = Dist_Param;
			Param_Index = 0;
			Seg_Mode = 1;
		}
		else                                 /* 退出参数界面：参数生效；有变化则次数 +1 */
		{
			if (Temp_Param_Set != Temp_Param || Dist_Param_Set != Dist_Param)
			{
				if (Change_Count < 65535) Change_Count++;
				Count_Save_Flag = 1;
			}
			Temp_Param = Temp_Param_Set;
			Dist_Param = Dist_Param_Set;
			Data_Index = 0;
			Seg_Mode = 0;
		}
	}

	if (Seg_Mode == 1)                       /* S16/S17 只在参数界面有效 */
	{
		switch (Key_Down)
		{
		case 16:                             /* S16：减 */
			if (Param_Index == 0)
			{
				if (Temp_Param_Set >= 2) Temp_Param_Set -= 2;
			}
			else
			{
				if (Dist_Param_Set >= 5) Dist_Param_Set -= 5;
			}
			break;
		case 17:                             /* S17：加（上限 99，不越界） */
			if (Param_Index == 0)
			{
				if (Temp_Param_Set <= 97) Temp_Param_Set += 2;
			}
			else
			{
				if (Dist_Param_Set <= 94) Dist_Param_Set += 5;
			}
			break;
		}
	}
}

/* 500ms 测一次温度（模板驱动读到的是上一次转换结果） */
void Temp_Proc(void)
{
	float t;

	if (Temp_Slow_Down < 500) return;
	Temp_Slow_Down = 0;

	t = rd_temperature();
	if (t < 0) t = 0;
	Temp_100x = (unsigned int)(t * 100);
}

/* 200ms 测一次距离，并刷新 DAC */
void Dist_Proc(void)
{
	if (Dist_Slow_Down < 200) return;
	Dist_Slow_Down = 0;

	Distance = Ut_Wave_Data();

	if (!Dac_Enable)
		Da_Write(20);                        /* 关闭：0.4V ≈ 20/255×5V */
	else if (Distance <= Dist_Param)
		Da_Write(102);                       /* 距离 <= 距离参数：2V */
	else
		Da_Write(204);                       /* 距离 >  距离参数：4V */
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned char p;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	if (Seg_Mode == 0)
	{
		switch (Data_Index)
		{
		case 0:                              /* 温度：C   25.75 */
			Seg_Buf[0]   = SEG_C;
			Seg_Buf[4]   = (Temp_100x >= 1000) ? Temp_100x / 1000 % 10 : SEG_OFF;
			Seg_Buf[5]   = Temp_100x / 100 % 10;
			Seg_Point[5] = 1;
			Seg_Buf[6]   = Temp_100x / 10 % 10;
			Seg_Buf[7]   = Temp_100x % 10;
			break;
		case 1:                              /* 距离：L      35（高位熄灭） */
			Seg_Buf[0] = SEG_L;
			Seg_Buf[5] = (Distance >= 100) ? Distance / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (Distance >= 10)  ? Distance / 10 % 10  : SEG_OFF;
			Seg_Buf[7] = Distance % 10;
			break;
		case 2:                              /* 变更次数：N       3（高位熄灭） */
			Seg_Buf[0] = SEG_N;
			Seg_Buf[3] = (Change_Count >= 10000) ? Change_Count / 10000 % 10 : SEG_OFF;
			Seg_Buf[4] = (Change_Count >= 1000)  ? Change_Count / 1000 % 10  : SEG_OFF;
			Seg_Buf[5] = (Change_Count >= 100)   ? Change_Count / 100 % 10   : SEG_OFF;
			Seg_Buf[6] = (Change_Count >= 10)    ? Change_Count / 10 % 10    : SEG_OFF;
			Seg_Buf[7] = Change_Count % 10;
			break;
		}
	}
	else                                     /* 参数：P  1   30 / P  2   35 */
	{
		p = (Param_Index == 0) ? Temp_Param_Set : Dist_Param_Set;
		Seg_Buf[0] = SEG_P;
		Seg_Buf[3] = Param_Index + 1;
		Seg_Buf[6] = p / 10 % 10;
		Seg_Buf[7] = p % 10;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	ucLed[0] = (Temp_100x > (unsigned int)Temp_Param * 100);   /* L1：温度 > 温度参数 */
	ucLed[1] = (Distance < Dist_Param);                          /* L2：距离 < 距离参数 */
	ucLed[2] = Dac_Enable;                                       /* L3：DAC 输出功能开启 */
	for (i = 3; i < 8; i++)
		ucLed[i] = 0;
}

/* 变更次数改变后写一次 EEPROM（2 字节，高字节在前） */
void Eeprom_Proc(void)
{
	if (!Count_Save_Flag) return;
	Count_Save_Flag = 0;

	EEPROM_Buf[0] = Change_Count >> 8;
	EEPROM_Buf[1] = Change_Count & 0xff;
	EEPROM_Write(EEPROM_Buf, 0, 2);
}

/* 一帧结束（10ms 无新字节）后解析：去掉末尾的 \r\n 再比较 */
void Uart_Proc(void)
{
	if (Uart_Index == 0) return;
	if (Uart_Tick < 10) return;

	ES = 0;
	while (Uart_Index > 0 &&
	       (Uart_Buf[Uart_Index - 1] == '\r' || Uart_Buf[Uart_Index - 1] == '\n'))
	{
		Uart_Index--;
		Uart_Buf[Uart_Index] = 0;
	}

	if (strcmp((char *)Uart_Buf, "ST") == 0)            /* $距离,温度（两位小数） */
		printf("$%u,%u.%02u\r\n", Distance, Temp_100x / 100, Temp_100x % 100);
	else if (strcmp((char *)Uart_Buf, "PARA") == 0)     /* #距离参数,温度参数 */
		printf("#%u,%u\r\n", (unsigned int)Dist_Param, (unsigned int)Temp_Param);
	else
		printf("ERROR\r\n");

	memset(Uart_Buf, 0, sizeof(Uart_Buf));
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
	if (Temp_Slow_Down < 60000) Temp_Slow_Down++;
	if (Dist_Slow_Down < 255) Dist_Slow_Down++;
	if (Key_Old && Key_Press_Time < 60000) Key_Press_Time++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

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

	EEPROM_Read(EEPROM_Buf, 0, 2);          /* 2. 读出变更次数（新芯片读出 0xFFFF 视为 0） */
	Change_Count = ((unsigned int)EEPROM_Buf[0] << 8) | EEPROM_Buf[1];
	if (Change_Count == 0xffff)
		Change_Count = 0;

	rd_temperature();                       /* 3. 先启动一次转换，避开上电 85℃ */
	Delay750ms();

	Timer1_Init();
	Uart1_Init();

	while (1)
	{
		Key_Proc();
		Temp_Proc();
		Dist_Proc();
		Seg_Proc();
		Led_Proc();
		Uart_Proc();
		Eeprom_Proc();
	}
}
