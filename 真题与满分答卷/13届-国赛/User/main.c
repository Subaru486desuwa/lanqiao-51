/*
 * ============================================================
 *  第十三届蓝桥杯单片机 国赛 —— 频率 / 湿度 / 测距 综合测量
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51
 *
 *  功能概述：
 *    NE555 测频率；RB2 电压(0~5V)线性模拟湿度(0~100%)；超声波测距。
 *    数码管 4 个界面：F 频率(Hz / kHz) → H 湿度 → A 距离(cm / m) → P 参数(P1 频率 P2 湿度 P3 距离)
 *    DAC：湿度 ≤ 湿度参数 输出 1V，≥80% 输出 5V，中间线性。
 *    继电器：距离 > 距离参数 吸合，否则断开；开关次数存 EEPROM，湿度界面长按 S7 清零。
 *    PWM：P05 输出 1kHz，频率 > 频率参数 时占空比 80%，否则 20%。
 *    LED：L1~L3 界面指示（对应参数页闪烁），L4~L6 三个量超参数指示。
 *
 *  跳线：J5 = BTN（独立按键 S4~S7），J13 短接 P34-SIGNAL（NE555）
 *  资源分配：
 *    定时器0 : 计数器模式，P34 对 NE555 脉冲计数
 *    定时器1 : 1ms 系统节拍（数码管/LED 扫描、减速、1s 闸门、闪烁、长按计时）
 *    定时器2 : 200us 节拍，产生 P05 的 1kHz PWM 并统一刷新 Y5（继电器）锁存器
 *              （本题没有串口，定时器 2 空出来做 PWM）
 *    PCA     : 超声波回波计时
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "iic.h"
#include "ultrasound.h"

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;
unsigned int  Key_Press_Time = 0;          /* 当前按键已按住的时间（ms） */

/* ======================= 减速计数（1ms 中断里自增） ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Ad_Slow_Down  = 0;           /* 100ms 采集湿度 + DAC */
unsigned char Ut_Slow_Down  = 0;           /* 200ms 测距 */

/* ======================= 业务数据 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 频率 F  1 湿度 H  2 距离 A  3 参数 P */
unsigned char Param_Index = 0;             /* 参数界面：0 P1 频率  1 P2 湿度  2 P3 距离 */
bit Freq_Unit_kHz = 0;                     /* 频率单位：0 Hz  1 kHz */
bit Dist_Unit_m = 0;                       /* 距离单位：0 cm  1 m */

unsigned int  Freq = 0;                    /* Hz（1s 闸门） */
unsigned int  Time_1s = 0;
unsigned char Humidity = 0;                /* %，0~100 */
unsigned int  Distance = 0;                /* cm */

unsigned char Freq_Set_10x = 90;           /* 频率参数 kHz×10：10~120（1.0~12.0），步进 5，默认 9.0 */
unsigned char Humi_Set = 40;               /* 湿度参数 %：10~60，步进 10，默认 40 */
unsigned char Dist_Set_10x = 6;            /* 距离参数 m×10：1~12（0.1~1.2），步进 1，默认 0.6 */

bit Relay_On = 0;                          /* 主循环写，定时器 2 中断读 */
unsigned int  Relay_Count = 0;             /* 继电器开关次数（掉电保存） */
idata unsigned char EEPROM_Buf[3] = {0, 0, 0};   /* [0]高字节 [1]低字节 [2]校验 0x5A */

unsigned char Pwm_Duty = 1;                /* 高电平所占的 200us 份数：4 = 80%，1 = 20% */
unsigned char Pwm_Count = 0;               /* 0~4，5 × 200us = 1ms = 1kHz */

bit Led_Blink = 0;                         /* 0.1s 翻转一次 */
unsigned char Blink_Count = 0;

/* ============================================================ */
/* 继电器开关次数写入 EEPROM（只在次数变化时调用） */
void Count_Save(void)
{
	EEPROM_Buf[0] = Relay_Count >> 8;
	EEPROM_Buf[1] = Relay_Count & 0xff;
	EEPROM_Buf[2] = 0x5a;
	EEPROM_Write(EEPROM_Buf, 0, 3);
}

void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	if (Key_Down)                               /* 按下时清零，按住期间在中断里累加 */
		Key_Press_Time = 0;

	switch (Key_Down)
	{
	case 4:                                     /* S4：F -> H -> A -> P -> F */
		Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 4;
		if (Seg_Disp_Mode == 3)
			Param_Index = 0;                    /* 进入参数界面从 P1 开始 */
		break;
	case 5:                                     /* S5：参数界面 P1 -> P2 -> P3 -> P1 */
		if (Seg_Disp_Mode == 3)
			Param_Index = (Param_Index + 1) % 3;
		break;
	case 6:
		if (Seg_Disp_Mode == 3)                 /* 参数界面：加（到上限后回到下限） */
		{
			switch (Param_Index)
			{
			case 0:
				Freq_Set_10x += 5;
				if (Freq_Set_10x > 120) Freq_Set_10x = 10;
				break;
			case 1:
				Humi_Set += 10;
				if (Humi_Set > 60) Humi_Set = 10;
				break;
			case 2:
				Dist_Set_10x += 1;
				if (Dist_Set_10x > 12) Dist_Set_10x = 1;
				break;
			}
		}
		else if (Seg_Disp_Mode == 2)            /* 测距界面：cm <-> m */
			Dist_Unit_m = !Dist_Unit_m;
		break;
	case 7:
		if (Seg_Disp_Mode == 3)                 /* 参数界面：减（到下限后回到上限） */
		{
			switch (Param_Index)
			{
			case 0:
				if (Freq_Set_10x <= 10) Freq_Set_10x = 120;
				else Freq_Set_10x -= 5;
				break;
			case 1:
				if (Humi_Set <= 10) Humi_Set = 60;
				else Humi_Set -= 10;
				break;
			case 2:
				if (Dist_Set_10x <= 1) Dist_Set_10x = 12;
				else Dist_Set_10x -= 1;
				break;
			}
		}
		else if (Seg_Disp_Mode == 0)            /* 频率界面：Hz <-> kHz */
			Freq_Unit_kHz = !Freq_Unit_kHz;
		break;
	}

	/* 湿度界面：长按 S7（≥1s）松开，清除继电器开关次数 */
	if (Key_Up == 7 && Seg_Disp_Mode == 1 && Key_Press_Time >= 1000)
	{
		Relay_Count = 0;
		Count_Save();
	}
}

/* 100ms：RB2 -> 湿度，湿度 -> DAC */
void Ad_Proc(void)
{
	unsigned char ad, dac;

	if (Ad_Slow_Down < 100) return;
	Ad_Slow_Down = 0;

	ad = Ad_Read(AD_RB2);
	Humidity = (unsigned int)ad * 100 / 255;               /* 0~5V 对应 0~100% */

	if (Humidity <= Humi_Set)
		dac = 51;                                          /* 1V */
	else if (Humidity >= 80)
		dac = 255;                                         /* 5V */
	else                                                   /* (Humi_Set,1V) ~ (80,5V) 两点式，Humi_Set ≤ 60 不会除 0 */
		dac = 51 + (unsigned int)(Humidity - Humi_Set) * 204 / (80 - Humi_Set);
	Da_Write(dac);
}

/* 200ms 测一次距离 */
void Ut_Proc(void)
{
	if (Ut_Slow_Down < 200) return;
	Ut_Slow_Down = 0;

	Distance = Ut_Wave_Data();
	if (Distance > 999)                                    /* 显示只有 3 位（9.99m），超量程按 999 处理 */
		Distance = 999;
}

/* 继电器 + 开关次数：状态每变化一次计 1 次并存 EEPROM */
void Relay_Proc(void)
{
	unsigned char now;

	now = (Distance > (unsigned int)Dist_Set_10x * 10);    /* 距离参数 m×10 -> cm */
	if (now != (unsigned char)Relay_On)
	{
		Relay_On = now;                                    /* 实际的锁存器在定时器 2 中断里刷新 */
		Relay_Count++;
		Count_Save();
	}

	/* PWM 占空比：频率 > 频率参数 80%，否则 20% */
	Pwm_Duty = (Freq > (unsigned int)Freq_Set_10x * 100) ? 4 : 1;
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int temp;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                     /* F   12345  /  F    12.3（kHz，1 位小数） */
		Seg_Buf[0] = SEG_F;
		if (!Freq_Unit_kHz)
		{
			Seg_Buf[3] = (Freq >= 10000) ? Freq / 10000 % 10 : SEG_OFF;
			Seg_Buf[4] = (Freq >= 1000) ? Freq / 1000 % 10 : SEG_OFF;
			Seg_Buf[5] = (Freq >= 100) ? Freq / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (Freq >= 10) ? Freq / 10 % 10 : SEG_OFF;
			Seg_Buf[7] = Freq % 10;
		}
		else
		{
			temp = Freq / 100;                  /* kHz ×10 */
			Seg_Buf[5] = (temp >= 100) ? temp / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = temp / 10 % 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = temp % 10;
		}
		break;
	case 1:                                     /* H       45 */
		Seg_Buf[0] = SEG_H;
		Seg_Buf[5] = (Humidity >= 100) ? Humidity / 100 % 10 : SEG_OFF;
		Seg_Buf[6] = (Humidity >= 10) ? Humidity / 10 % 10 : SEG_OFF;
		Seg_Buf[7] = Humidity % 10;
		break;
	case 2:                                     /* A      123  /  A     1.23（m，2 位小数） */
		Seg_Buf[0] = SEG_A;
		if (!Dist_Unit_m)
		{
			Seg_Buf[5] = (Distance >= 100) ? Distance / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (Distance >= 10) ? Distance / 10 % 10 : SEG_OFF;
		}
		else
		{
			Seg_Buf[5] = Distance / 100 % 10;
			Seg_Point[5] = 1;
			Seg_Buf[6] = Distance / 10 % 10;
		}
		Seg_Buf[7] = Distance % 10;
		break;
	case 3:                                     /* P1    9.0  /  P2     40  /  P3    0.6 */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[1] = Param_Index + 1;
		switch (Param_Index)
		{
		case 0:
			Seg_Buf[5] = (Freq_Set_10x >= 100) ? Freq_Set_10x / 100 : SEG_OFF;
			Seg_Buf[6] = Freq_Set_10x / 10 % 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = Freq_Set_10x % 10;
			break;
		case 1:
			Seg_Buf[6] = Humi_Set / 10;
			Seg_Buf[7] = Humi_Set % 10;
			break;
		case 2:
			Seg_Buf[6] = Dist_Set_10x / 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = Dist_Set_10x % 10;
			break;
		}
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	/* L1~L3：在对应测量界面点亮；在参数界面对应的参数页 0.1s 闪烁；其余熄灭 */
	for (i = 0; i < 3; i++)
	{
		if (Seg_Disp_Mode == i)
			ucLed[i] = 1;
		else if (Seg_Disp_Mode == 3 && Param_Index == i)
			ucLed[i] = Led_Blink;
		else
			ucLed[i] = 0;
	}
	ucLed[3] = (Freq > (unsigned int)Freq_Set_10x * 100);        /* L4：频率 > 频率参数 */
	ucLed[4] = (Humidity > Humi_Set);                            /* L5：湿度 > 湿度参数 */
	ucLed[5] = (Distance > (unsigned int)Dist_Set_10x * 10);     /* L6：距离 > 距离参数 */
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

void Timer2_Init(void)          /* 200 微秒@12.000MHz（定时器 2 固定 16 位自动重装） */
{
	AUXR &= 0xFB;               /* 12T */
	T2L = 0x38;                 /* 65536 - 200 = 0xFF38 */
	T2H = 0xFF;
	AUXR |= 0x10;               /* 启动定时器 2 */
	IE2 |= 0x04;                /* ET2 = 1 */
	EA = 1;
}

void Timer1_Isr(void) interrupt 3
{
	Key_Slow_Down++;
	Seg_Slow_Down++;
	Ad_Slow_Down++;
	Ut_Slow_Down++;
	if (Key_Old && Key_Press_Time < 60000) Key_Press_Time++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	if (++Time_1s >= 1000)                      /* NE555 1s 闸门 */
	{
		Time_1s = 0;
		TR0 = 0;
		Freq = ((unsigned int)TH0 << 8) | TL0;
		TH0 = 0;
		TL0 = 0;
		TR0 = 1;
	}

	if (++Blink_Count >= 100)                   /* 0.1s 翻转 */
	{
		Blink_Count = 0;
		Led_Blink = !Led_Blink;
	}
}

/* 200us：P05 1kHz PWM + 继电器，Y5 锁存器只在这里写（与 Timer1 同优先级，不会互相打断） */
void Timer2_Isr(void) interrupt 12
{
	unsigned char state = 0;

	if (++Pwm_Count >= 5)
		Pwm_Count = 0;
	if (Pwm_Count < Pwm_Duty)
		state |= DEV_MOTOR;
	if (Relay_On)
		state |= DEV_RELAY;
	Device_Disp(state);
}

void main(void)
{
	System_Init();                              /* 1. 关 LED/蜂鸣器/继电器 */

	EEPROM_Read(EEPROM_Buf, 0, 3);              /* 2. 恢复继电器开关次数：校验字节不对（新芯片）就从 0 开始 */
	if (EEPROM_Buf[2] == 0x5a)
		Relay_Count = ((unsigned int)EEPROM_Buf[0] << 8) | EEPROM_Buf[1];
	else
	{
		Relay_Count = 0;
		Count_Save();
	}

	Ad_Slow_Down = 100;                         /* 3. 主循环第一圈就采集湿度、测距 */
	Ut_Slow_Down = 200;

	Timer0_Init();
	Timer1_Init();
	Timer2_Init();

	while (1)
	{
		Key_Proc();
		Ad_Proc();
		Ut_Proc();
		Relay_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
