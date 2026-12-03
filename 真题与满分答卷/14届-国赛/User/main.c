/*
 * ============================================================
 *  第十四届蓝桥杯单片机 国赛 —— 超声波测距机（参考满分答卷）
 *  芯片 IAP15F2K61S2 @12MHz   Keil C51 小模式
 *
 *  功能概述：
 *    - 测距界面：温度(xx.x) + “-” + 距离（S5 切换 cm / m）
 *        距离 = 超声波时间 × 传输速度 / 2 + 校准值
 *    - 参数界面：P1 距离参数（10~90，步进 10，默认 40）
 *                P2 温度参数（0~80，步进 1，默认 30）
 *    - 工厂模式：F1 校准值（-90~90，步进 5，默认 0）
 *                F2 传输速度（10~9990m/s，步进 10，默认 340）
 *                F3 DAC 输出下限（0.1~2.0V，步进 0.1，默认 1.0）
 *    - 测距界面 S8：记录 6s 距离（每 200ms 一个点，共 30 点，记录期间按键无效）
 *      测距界面 S9：DAC 按同样节奏逐点输出已记录的数据
 *        距离 ≤10cm 输出下限，≥90cm 输出 5V，中间线性
 *    - S8+S9 同时按下 2s：恢复出厂设置（5 个参数回到默认值）
 *    - LED：测距界面 L1~L8 以二进制显示距离（≥255cm 全亮）；参数界面 L8 亮；
 *           工厂模式 L1 以 0.1s 闪烁
 *    - 继电器：距离参数-5 ≤ 距离 ≤ 距离参数+5 且 温度 ≤ 温度参数 时吸合
 *
 *  按键（矩阵 J5=KBD）：S4 界面  S5 子界面/单位  S8 加/记录  S9 减/DAC 输出  S8+S9 长按复位
 *  跳线：J5 = KBD
 *
 *  资源分配：
 *    定时器1 : 1ms 节拍（扫描、减速、200ms 记录/回放节拍、闪烁、长按计时）
 *    PCA     : 超声波回波计时（1us/计数）
 *    （定时器0 / 定时器2 本题不用）
 * ============================================================
 */
#include <STC15F2K60S2.H>
#include "init.h"
#include "led.h"
#include "seg.h"
#include "key.h"
#include "onewire.h"
#include "iic.h"
#include "ultrasound.h"

#define REC_NUM  30                        /* 6s / 200ms = 30 个点 */

/* ======================= 显示 / LED ======================= */
idata unsigned char Seg_Buf[8]   = {SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF, SEG_OFF};
idata unsigned char Seg_Point[8] = {0, 0, 0, 0, 0, 0, 0, 0};
idata unsigned char ucLed[8]     = {0, 0, 0, 0, 0, 0, 0, 0};
unsigned char Seg_Pos = 0;

/* ======================= 按键 ======================= */
unsigned char Key_Val = 0, Key_Old = 0, Key_Down = 0, Key_Up = 0;
unsigned int  Key_Press_Time = 0;          /* 当前按键（组合）已按住的时间（ms） */
bit Combo_Flag = 0;                        /* 本次按下过程中出现过 S8+S9 组合 */
bit Long_Flag = 0;                         /* 本次组合长按已经触发过复位 */

/* ======================= 减速计数 ======================= */
unsigned char Key_Slow_Down = 0;           /* 10ms  */
unsigned char Seg_Slow_Down = 0;           /* 100ms */
unsigned char Data_Slow_Down = 0;          /* 100ms */
unsigned char Data_Tick = 0;               /* 100ms 计数，8 次读一次温度 */

/* ======================= 界面 ======================= */
unsigned char Seg_Disp_Mode = 0;           /* 0 测距  1 参数  2 工厂 */
unsigned char Sub_Mode = 0;                /* 参数：0 P1 1 P2；工厂：0 F1 1 F2 2 F3 */
bit Unit_M = 0;                            /* 测距单位：0 cm  1 m */

/* ======================= 参数（括号内为出厂值） ======================= */
unsigned char Para_Dist = 40;              /* 距离参数 cm（40） */
unsigned char Para_Temp = 30;              /* 温度参数 ℃（30） */
int           Calib = 0;                   /* 校准值 cm，可为负（0） */
unsigned int  Speed = 340;                 /* 传输速度 m/s（340） */
unsigned char Dac_Low_10x = 10;            /* DAC 输出下限 ×10（1.0V） */

/* ======================= 测量数据 ======================= */
unsigned int  Temperature_10x = 0;         /* 温度 ×10 */
unsigned int  Distance = 0;                /* 校准后的距离 cm（0~9999） */

/* ======================= 记录 / 回放 ======================= */
idata unsigned char Rec_Buf[REC_NUM] = {0};/* 距离（>255 记为 255，对 DAC 输出没有影响） */
bit Rec_Flag = 0;                          /* 正在记录 */
bit Rec_Valid = 0;                         /* 已有一组完整记录 */
bit Play_Flag = 0;                         /* 正在 DAC 输出 */
bit Rec_Tick = 0;                          /* 中断每 200ms 置 1 */
unsigned char Rec_Index = 0;
unsigned char Rec_Ms = 0;

bit Led_Blink = 0;                         /* 0.1s 翻转一次 */
unsigned char Blink_Count = 0;

/* ============================================================ */
/* 记录的距离 -> DAC 数字量：≤10cm 输出下限，≥90cm 输出 5V，中间线性 */
unsigned char Dac_Calc(unsigned char dist)
{
	unsigned int low_100x;                   /* 下限电压 ×100 */
	unsigned int v_100x;                     /* 输出电压 ×100 */

	low_100x = (unsigned int)Dac_Low_10x * 10;
	if (dist <= 10)
		v_100x = low_100x;
	else if (dist >= 90)
		v_100x = 500;
	else    /* 最大 490*79 = 38710，C51 的 int 只有 16 位，必须用 unsigned int 计算 */
		v_100x = low_100x + (500 - low_100x) * (unsigned int)(dist - 10) / 80;

	return (unsigned char)(v_100x * 51 / 100);   /* 5.00V -> 255 */
}

void Factory_Reset(void)
{
	Para_Dist = 40;
	Para_Temp = 30;
	Calib = 0;
	Speed = 340;
	Dac_Low_10x = 10;
}

/* 参数界面 / 工厂模式下的加减（add = 1 加，0 减），到边界停住 */
void Para_Change(unsigned char add)
{
	if (Seg_Disp_Mode == 1)
	{
		if (Sub_Mode == 0)
		{
			if (add) { if (Para_Dist < 90) Para_Dist += 10; }
			else     { if (Para_Dist > 10) Para_Dist -= 10; }
		}
		else
		{
			if (add) { if (Para_Temp < 80) Para_Temp++; }
			else     { if (Para_Temp > 0)  Para_Temp--; }
		}
	}
	else if (Seg_Disp_Mode == 2)
	{
		switch (Sub_Mode)
		{
		case 0:
			if (add) { if (Calib < 90)  Calib += 5; }
			else     { if (Calib > -90) Calib -= 5; }
			break;
		case 1:
			if (add) { if (Speed < 9990) Speed += 10; }
			else     { if (Speed > 10)   Speed -= 10; }
			break;
		case 2:
			if (add) { if (Dac_Low_10x < 20) Dac_Low_10x++; }
			else     { if (Dac_Low_10x > 1)  Dac_Low_10x--; }
			break;
		}
	}
}

void Record_Start(void)
{
	Rec_Valid = 0;                           /* 新的一组覆盖旧数据，录满 30 点才算有效 */
	Rec_Index = 0;
	Rec_Ms = 0;
	Rec_Tick = 0;
	Rec_Flag = 1;
}

void Play_Start(void)
{
	if (!Rec_Valid) return;                  /* 还没有记录过：S9 无效 */
	Da_Write(Dac_Calc(Rec_Buf[0]));          /* 第 1 个点立即输出，之后每 200ms 一个 */
	Rec_Index = 1;
	Rec_Ms = 0;
	Rec_Tick = 0;
	Play_Flag = 1;
}

/* ============================================================ */
void Key_Proc(void)
{
	if (Key_Slow_Down < 10) return;
	Key_Slow_Down = 0;

	Key_Val  = Key_Read();
	Key_Down = Key_Val & (Key_Val ^ Key_Old);
	Key_Up   = ~Key_Val & (Key_Val ^ Key_Old);
	Key_Old  = Key_Val;

	if (Key_Down)                            /* 组合键出现时 Key_Down 也非 0，计时从组合按下算起 */
		Key_Press_Time = 0;
	if (Key_Val == KEY_S8_S9)
		Combo_Flag = 1;

	if (!Rec_Flag)                           /* 记录的 6s 内所有按键无效 */
	{
		/* S8+S9 同时按住 2s：恢复出厂设置（按住到时间立即执行，只执行一次） */
		if (Key_Old == KEY_S8_S9 && Key_Press_Time >= 2000 && !Long_Flag)
		{
			Long_Flag = 1;
			Factory_Reset();
		}

		switch (Key_Down)
		{
		case 4:                              /* 测距 -> 参数 -> 工厂 -> 测距 */
			Seg_Disp_Mode = (Seg_Disp_Mode + 1) % 3;
			Sub_Mode = 0;                    /* 进入参数/工厂模式都从第 1 个子界面开始 */
			break;
		case 5:
			if (Seg_Disp_Mode == 0)
				Unit_M = !Unit_M;            /* 测距界面：cm / m */
			else if (Seg_Disp_Mode == 1)
				Sub_Mode = (Sub_Mode + 1) % 2;
			else
				Sub_Mode = (Sub_Mode + 1) % 3;
			break;
		case 8:                              /* 参数/工厂：加（按下立即生效） */
			Para_Change(1);
			break;
		case 9:                              /* 参数/工厂：减 */
			Para_Change(0);
			break;
		}

		/*
		 * 测距界面的 S8（记录）/ S9（DAC 输出）在松开时执行，且本次按下过程中没出现过 S8+S9 组合。
		 * 原因：人手同时按两个键总有先后，若按下就执行，先按下的 S8 会启动记录，
		 * 而记录期间按键无效，组合长按复位就永远做不成。
		 */
		if (Seg_Disp_Mode == 0 && !Combo_Flag)
		{
			if (Key_Up == 8 && !Play_Flag)
				Record_Start();
			else if (Key_Up == 9)
				Play_Start();
		}
	}

	if (Key_Val == 0)                        /* 全部松开：组合状态复位 */
	{
		Combo_Flag = 0;
		Long_Flag = 0;
	}
}

void Data_Proc(void)
{
	unsigned int raw;
	long dist;
	float t;

	if (Data_Slow_Down < 100) return;        /* 100ms 测一次距离（记录每 200ms 取一次，保证是新数据） */
	Data_Slow_Down = 0;

	raw = Ut_Wave_Data(Speed);
	if (raw != ULT_NO_ECHO)                  /* 无回波时保持上次结果，不要跳成 0 */
	{
		dist = (long)raw + Calib;            /* 校准值可为负，用有符号数计算 */
		if (dist < 0) dist = 0;
		if (dist > 9999) dist = 9999;
		Distance = (unsigned int)dist;
	}

	if (++Data_Tick >= 8)                    /* 800ms 读一次温度 */
	{
		Data_Tick = 0;
		t = rd_temperature();
		Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;
	}
}

/* 200ms 节拍到了就记一个点 / 输出一个点 */
void Rec_Proc(void)
{
	if (!Rec_Tick) return;
	Rec_Tick = 0;

	if (Rec_Flag)
	{
		Rec_Buf[Rec_Index] = (Distance > 255) ? 255 : (unsigned char)Distance;
		if (++Rec_Index >= REC_NUM)
		{
			Rec_Flag = 0;
			Rec_Valid = 1;
		}
	}
	else if (Play_Flag)
	{
		if (Rec_Index < REC_NUM)
			Da_Write(Dac_Calc(Rec_Buf[Rec_Index++]));
		else
			Play_Flag = 0;                   /* 6s 输出完毕，DAC 保持最后一个点 */
	}
}

void Seg_Proc(void)
{
	unsigned char i;
	unsigned int t, d;
	unsigned char abs_calib;

	if (Seg_Slow_Down < 100) return;
	Seg_Slow_Down = 0;

	for (i = 0; i < 8; i++)
	{
		Seg_Buf[i]   = SEG_OFF;
		Seg_Point[i] = 0;
	}

	switch (Seg_Disp_Mode)
	{
	case 0:                                  /* 测距：25.6-  85（cm） / 25.6-0.85（m） */
		t = (Temperature_10x > 999) ? 999 : Temperature_10x;
		Seg_Buf[0] = t / 100 % 10;
		Seg_Buf[1] = t / 10 % 10;
		Seg_Point[1] = 1;
		Seg_Buf[2] = t % 10;
		Seg_Buf[3] = SEG_LINE;
		d = Distance;
		if (!Unit_M)                         /* cm：整数，高位熄灭 */
		{
			Seg_Buf[4] = (d >= 1000) ? d / 1000 % 10 : SEG_OFF;
			Seg_Buf[5] = (d >= 100) ? d / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (d >= 10) ? d / 10 % 10 : SEG_OFF;
			Seg_Buf[7] = d % 10;
		}
		else                                 /* m：两位小数，十位为 0 时熄灭 */
		{
			Seg_Buf[4] = (d >= 1000) ? d / 1000 % 10 : SEG_OFF;
			Seg_Buf[5] = d / 100 % 10;
			Seg_Point[5] = 1;
			Seg_Buf[6] = d / 10 % 10;
			Seg_Buf[7] = d % 10;
		}
		break;

	case 1:                                  /* 参数：P1    40 / P2    30 */
		Seg_Buf[0] = SEG_P;
		Seg_Buf[1] = Sub_Mode + 1;
		d = (Sub_Mode == 0) ? Para_Dist : Para_Temp;
		Seg_Buf[6] = (d >= 10) ? d / 10 % 10 : SEG_OFF;
		Seg_Buf[7] = d % 10;
		break;

	case 2:                                  /* 工厂模式 */
		Seg_Buf[0] = SEG_F;
		Seg_Buf[1] = Sub_Mode + 1;
		if (Sub_Mode == 0)                   /* F1 校准值：F1    -5 / F1   -90 / F1    10 */
		{
			abs_calib = (Calib < 0) ? (unsigned char)(-Calib) : (unsigned char)Calib;
			if (abs_calib >= 10)
			{
				Seg_Buf[6] = abs_calib / 10;
				Seg_Buf[7] = abs_calib % 10;
				if (Calib < 0) Seg_Buf[5] = SEG_LINE;   /* 负号紧贴最高位 */
			}
			else
			{
				Seg_Buf[7] = abs_calib;
				if (Calib < 0) Seg_Buf[6] = SEG_LINE;
			}
		}
		else if (Sub_Mode == 1)              /* F2 传输速度：F2   340 */
		{
			d = Speed;
			Seg_Buf[4] = (d >= 1000) ? d / 1000 % 10 : SEG_OFF;
			Seg_Buf[5] = (d >= 100) ? d / 100 % 10 : SEG_OFF;
			Seg_Buf[6] = (d >= 10) ? d / 10 % 10 : SEG_OFF;
			Seg_Buf[7] = d % 10;
		}
		else                                 /* F3 DAC 输出下限：F3   1.0 */
		{
			Seg_Buf[6] = Dac_Low_10x / 10;
			Seg_Point[6] = 1;
			Seg_Buf[7] = Dac_Low_10x % 10;
		}
		break;
	}
}

void Led_Proc(void)
{
	unsigned char i;

	for (i = 0; i < 8; i++)
		ucLed[i] = 0;

	if (Seg_Disp_Mode == 0)                  /* 测距：L1(bit0) ~ L8(bit7) 二进制显示距离 */
	{
		for (i = 0; i < 8; i++)
			ucLed[i] = (Distance >= 255) ? 1 : ((Distance >> i) & 0x01);
	}
	else if (Seg_Disp_Mode == 1)             /* 参数界面：L8 点亮 */
		ucLed[7] = 1;
	else                                     /* 工厂模式：L1 0.1s 闪烁 */
		ucLed[0] = Led_Blink;

	/* 继电器：距离在 [P1-5, P1+5] 内且温度 ≤ P2 时吸合（Distance+5 >= P1 写法避免无符号减法下溢） */
	Relay((Distance + 5 >= Para_Dist) && (Distance <= Para_Dist + 5) &&
	      (Temperature_10x <= (unsigned int)Para_Temp * 10));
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
	if (Key_Old && Key_Press_Time < 60000) Key_Press_Time++;

	Seg_Pos = (Seg_Pos + 1) % 8;
	Seg_Disp(Seg_Pos, Seg_Buf[Seg_Pos], Seg_Point[Seg_Pos]);
	Led_Disp(ucLed);

	/* 记录 / 回放的 200ms 节拍 */
	if (Rec_Flag || Play_Flag)
	{
		if (++Rec_Ms >= 200)
		{
			Rec_Ms = 0;
			Rec_Tick = 1;
		}
	}

	/* 0.1s 闪烁节拍 */
	if (++Blink_Count >= 100)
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
	float t;

	System_Init();                           /* 第一句：关 LED/蜂鸣器/继电器 */

	rd_temperature();                        /* 先启动一次转换，避开上电 85℃ */
	Delay750ms();
	t = rd_temperature();
	Temperature_10x = (t > 0) ? (unsigned int)(t * 10) : 0;

	Timer1_Init();

	while (1)
	{
		Key_Proc();
		Data_Proc();
		Rec_Proc();
		Seg_Proc();
		Led_Proc();
	}
}
