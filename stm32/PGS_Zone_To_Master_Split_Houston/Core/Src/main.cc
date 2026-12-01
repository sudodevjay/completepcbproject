/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <stdlib.h>
#include <cstdlib>
#include <cstring>
#include "LiquidCrystal_I2C_STM32.h"
#include "Read_key.h"
#include "Settings.h"
#include "AT24C512.h"
#include "HWprofile.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */


/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;
I2C_HandleTypeDef hi2c3;
DMA_HandleTypeDef hdma_i2c1_tx;

TIM_HandleTypeDef htim3;

UART_HandleTypeDef huart4;
UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
char buf[20];
static uint32_t last_update = 0;
int cnt=0;

unsigned char  txbuffer[4];

#define MAX_SENSORS 99			//sensor max
#define MAX_DATA_LEN 99*4		//because each sensor have 4 byte length 50*4=200 +50 for noise data

typedef struct {
    unsigned char device_id;
    unsigned char data;
} SensorData;
//struct typedef for device id and data
extern char Zone_ID,Number_of_display,Total_Sensor;

SensorData sensors[MAX_SENSORS]; 	// array to save device id with data
unsigned char RxData6[MAX_DATA_LEN] = {};
unsigned char RxData[20] = {};
unsigned char Zone_rx[20] = {};
unsigned char Zone_tx[250] = {};
volatile uint32_t Zone_Request_Count = 0;
volatile uint32_t Zone_Reply_Count = 0;
volatile uint32_t Zone_Reply_Error_Count = 0;
volatile uint32_t Zone_Rx_Error_Count = 0;
volatile uint32_t Zone_Rx_Rearm_Fail_Count = 0;
volatile uint16_t Zone_Reply_Last_Length = 0;
uint8_t Zone_Request_Last[7] = {};
uint8_t Zone_Reply_Last[128] = {};
volatile uint32_t Sensor_Tx_Packet_Count = 0;
volatile uint32_t Sensor_Tx_Error_Count = 0;
volatile uint32_t Sensor_Rx_Event_Count = 0;
volatile uint32_t Sensor_Rx_F5_Packet_Count = 0;
volatile uint32_t Sensor_Parsed_Frame_Count = 0;
volatile uint32_t Sensor_Rx_Error_Count = 0;
volatile uint16_t Sensor_Tx_Last_Length = 0;
volatile uint16_t Sensor_Rx_Last_Length = 0;
volatile uint8_t Sensor_Parsed_Last_ID = 0;
volatile uint8_t Sensor_Parsed_Last_Status = 0;
uint8_t Sensor_Tx_Last[5] = {};
uint8_t Sensor_Rx_Last[20] = {};
volatile uint16_t rx6_wr  = 0;   // write index (rolls)
volatile uint16_t rx6_len = 0;   // last packet length

char device_id=0,sensor_index=0;
volatile char timer1=0,flag1=0,timer2=0,flag2=0;	/* changed in TIM3 interrupt */
int eng = 0;
int diseng = 0;
int error = 0;
int nocom = 0;
int total=0;

char flg=0;
static uint8_t zone_request_frame[7] = {};
static uint8_t zone_request_frame_len = 0;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_I2C1_Init(void);
static void MX_I2C3_Init(void);
static void MX_TIM3_Init(void);
static void MX_UART4_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_USART2_UART_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
LiquidCrystal_I2C lcd(&hi2c1, 0x27, 20, 4);
#define US_TO_CYC(us) ((us) * (SystemCoreClock / 1000000))
#define DWT_NOW()     (DWT->CYCCNT)
#define DWT_ELAPSED(start) (DWT->CYCCNT - (start))

void DWT_Init(void)
{
    // Enable TRC
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    // Reset the cycle counter
    DWT->CYCCNT = 0;
    // Enable the cycle counter
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}
/* Independent watchdog: LSI ~32 kHz / 64 = 500 Hz, reload 2500 → ~5 s
   (3.4–9 s over LSI tolerance). If the firmware ever gets stuck, the MCU
   resets itself and continues. Frozen while the debugger halts the CPU. */
static void Watchdog_Start(void)
{
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;
    IWDG->KR  = 0x5555U;        /* unlock PR/RLR */
    IWDG->PR  = 4U;             /* prescaler /64 */
    IWDG->RLR = 2500U;
    IWDG->KR  = 0xAAAAU;        /* reload */
    IWDG->KR  = 0xCCCCU;        /* start */
}

/* LCD I2C bus recovery (STM32F4 I2C can stay BUSY after noise on the cable).
   Free the bus with 9 SCL clocks + STOP, re-init I2C1 and the LCD. */
static void LCD_I2C_Recover(void)
{
    static uint32_t last_try = 0;
    if (!lcd.hasFault())
        return;
    if ((HAL_GetTick() - last_try) < 5000U)   /* retry at most every 5 s */
        return;
    last_try = HAL_GetTick();

    HAL_I2C_DeInit(&hi2c1);

    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOB_CLK_ENABLE();
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6 | GPIO_PIN_7, GPIO_PIN_SET);
    g.Pin   = GPIO_PIN_6 | GPIO_PIN_7;      /* PB6 = SCL, PB7 = SDA */
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &g);

    for (uint8_t i = 0; i < 9; i++)         /* clock out a stuck slave */
    {
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_RESET);
        for (volatile uint32_t d = 0; d < 200; d++);
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_SET);
        for (volatile uint32_t d = 0; d < 200; d++);
    }
    /* STOP condition: SDA low → high while SCL high */
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_RESET);
    for (volatile uint32_t d = 0; d < 200; d++);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_SET);
    for (volatile uint32_t d = 0; d < 200; d++);

    /* Reset the I2C peripheral itself, then normal init (restores AF pins) */
    __HAL_RCC_I2C1_FORCE_RESET();
    __HAL_RCC_I2C1_RELEASE_RESET();
    hi2c1.State = HAL_I2C_STATE_RESET;
    if (HAL_I2C_Init(&hi2c1) != HAL_OK)
        return;                              /* stays faulty, retry later */

    WDT_KICK();
    lcd.clearFault();
    lcd.begin(20, 4);
    lcd.backlight();
    flg = 0;                                 /* redraw header */
}

uint16_t calculate_diseng(uint8_t start, uint8_t stop)
{
    uint16_t cnt = 0;

    for (uint8_t i = start; i <= stop; i++)
    {
        if (sensors[i].data == 0x02)  // DISENG
            cnt++;
    }
    return cnt;
}

void build_tx_packet(uint8_t device_id)
{
    uint8_t sum = 3;        // initial sum for XOR checksum
    txbuffer[0] = 0xFA;     // Fixed header
    txbuffer[1] = device_id; // Device ID
    txbuffer[2] = 0x01;     // Fixed command

    // Calculate checksum: sum XOR txbuffer bytes
    sum ^= txbuffer[0];
    sum ^= txbuffer[1];
    sum ^= txbuffer[2];

    txbuffer[3] = sum;      // Checksum as END byte
}

static void Send_Sensor_Command(const uint8_t *packet, uint16_t length)
{
    uint16_t saved_length = length;
    if (saved_length > sizeof(Sensor_Tx_Last))
        saved_length = sizeof(Sensor_Tx_Last);

    memset(Sensor_Tx_Last, 0, sizeof(Sensor_Tx_Last));
    memcpy(Sensor_Tx_Last, packet, saved_length);
    Sensor_Tx_Last_Length = length;

    if (HAL_UART_Transmit(&huart4, (uint8_t *)packet, length, 0xFFFF) == HAL_OK)
        Sensor_Tx_Packet_Count++;
    else
        Sensor_Tx_Error_Count++;
}

/*This Function will send request to max sensor */
void send_scan_to_all_devices()
{
	uint8_t txbuf1[] = {0xAA, 0x81, 0x16, 0x00, 0x3E};
	uint8_t txbuf2[] = {0xAA, 0x82, 0x16, 0x00, 0x3D};
	uint8_t txbuf3[] = {0xAA, 0x83, 0x16, 0x00, 0x3C};
	uint8_t txbuf4[] = {0xAA, 0x80, 0x16, 0x00, 0x3F};

	while (1)
	{
	    WDT_KICK();
	    Send_Sensor_Command(txbuf1, sizeof(txbuf1));
	    HAL_Delay(25);

	    Send_Sensor_Command(txbuf2, sizeof(txbuf2));
	    HAL_Delay(25);

	    Send_Sensor_Command(txbuf3, sizeof(txbuf3));
	    HAL_Delay(25);

	    Send_Sensor_Command(txbuf4, sizeof(txbuf4));
	    HAL_Delay(25);

	    Send_Sensor_Command(txbuf1, sizeof(txbuf1));
		HAL_Delay(25);

		Send_Sensor_Command(txbuf2, sizeof(txbuf2));
		HAL_Delay(25);

		Send_Sensor_Command(txbuf3, sizeof(txbuf3));
		HAL_Delay(25);

		Send_Sensor_Command(txbuf4, sizeof(txbuf4));
		HAL_Delay(25);
	    break;
	}

    for ( device_id = 1; device_id <= Total_Sensor; device_id++)
    {
        WDT_KICK();
        build_tx_packet(device_id);
        Send_Sensor_Command(txbuffer, sizeof(txbuffer));
        HAL_Delay(25);  // small delay to avoid UART overlapping (adjust as needed)
    }
   timer2=0;
   flag2=1;
}



//void LCD_Show(uint8_t TS, uint8_t TO,uint8_t TV, uint8_t TE, uint8_t NC)
//{
//    char buf[21];
//    if (DWT_ELAPSED(last_update) > 1000)// 5000us = 5ms
//	  {
//		  if( flg==0)
//		  {
//			  lcd.clear();
//			  lcd.setCursor(0,0);
//			  lcd.print("   HOUSTON SYSTEM   ");
//			  lcd.setCursor(0,1);
//			  lcd.print("********************");
//			  flg=1;
//			  }
//	  }
//    // Line 3: Disengaged + Error
//    lcd.setCursor(0, 2);
//    snprintf(buf, sizeof(buf), "TS=%02d TO=%02d TV=%02d   ", TS, TO, TV);
//    lcd.print(buf);
//
//    // Line 4: Total + Engaged + NoComm
//    lcd.setCursor(0, 3);
//    snprintf(buf, sizeof(buf), "    TE=%02d  NC=%02d   ", TE, NC);
//    lcd.print(buf);
//}
void LCD_Show(uint8_t TS,uint8_t TD,uint8_t TV,uint8_t TO,uint8_t EN,uint8_t DS)
{
    char buf[21];

    /* Never draw over a settings screen. */
    if (DisMenu != MIAN_PAGE)
        return;

    /* Header is redrawn whenever a menu/settings screen cleared the LCD (flg = 0). */
    if (flg == 0)
    {
        lcd.clear();
        lcd.setCursor(0, 0);
        lcd.print("  HOUSTON SYSTEMS   ");
        lcd.setCursor(0, 1);
        lcd.print("********************");
        flg = 1;
    }

    /* -------- Line 3 -------- */
    lcd.setCursor(0, 2);
    snprintf(buf, sizeof(buf),
             "TS=%02d TD=%02d TV=%02d ",
             TS, TD, TV);
    lcd.print(buf);

    /* -------- Line 4 -------- */
    lcd.setCursor(0, 3);
    snprintf(buf, sizeof(buf),
             "TO=%02d E/N=%02d DS=%02d",
             TO, EN, DS);
    lcd.print(buf);
}

void Update_All_Displays(void)
{
    char txbuf[64];

    for (uint8_t d = 0; d < Number_of_display && d < MAX_DISPLAY; d++)
    {
        uint16_t diseng = 0;
        WDT_KICK();

        /* Sensor ID range for this display (start 0 = sensor ID 1).
           Stop is clamped to Total_Sensor instead of skipping the display,
           otherwise the display never gets updated and keeps showing 00. */
        uint8_t id_start = (Displays[d].sensor_start == 0) ? 1 : Displays[d].sensor_start;
        uint8_t id_stop  = Displays[d].sensor_stop;
        if (id_stop > (uint8_t)Total_Sensor)
            id_stop = (uint8_t)Total_Sensor;

        /* Count vacant (0x02) sensors by their real device ID, not by the
           order in which the replies arrived in sensors[]. */
        if (id_stop >= id_start)
        {
            for (uint8_t i = 0; i < (uint8_t)Total_Sensor && i < MAX_SENSORS; i++)
            {
                if (sensors[i].device_id >= id_start &&
                    sensors[i].device_id <= id_stop &&
                    sensors[i].data == 0x02)
                    diseng++;
            }
        }

        const char *mode_str;
        switch (Displays[d].mode)
        {
            case 0: mode_str = ""; break;
            case 1: mode_str = "#u#"; break;
            case 2: mode_str = "#d#"; break;
            case 3: mode_str = "#l#"; break;
            case 4: mode_str = "#r#"; break;
            default: mode_str = ""; break;
        }

        char color_char = 'R';
        if (Displays[d].color == 2) color_char = 'G';
        else if (Displays[d].color == 3) color_char = 'B';

        char clearbuf[16];
        snprintf(clearbuf, sizeof(clearbuf), "|C|%d|6|", Displays[d].id);
        HAL_UART_Transmit(&huart2, (uint8_t *)clearbuf, strlen(clearbuf), 0xFFFF);
        HAL_Delay(300);

        if (Displays[d].mode == 0)
        {
            snprintf(txbuf, sizeof(txbuf), "|C|%d|4|1|28-0-%03lu|",
                     Displays[d].id, (unsigned long)diseng);
        }
        else
        {
            /* Arrow + 2 digits fits the panel (same as Zone Combi).
               With 3 digits the last digit was cut off -> "00" instead of "001". */
            snprintf(txbuf, sizeof(txbuf), "|C|%d|4|1|28-0-%s%c%02lu|",
                     Displays[d].id, mode_str, color_char, (unsigned long)diseng);
        }

        HAL_UART_Transmit(&huart2, (uint8_t *)txbuf, strlen(txbuf), 0xFFFF);
        HAL_Delay(20);

    }
}

/* ===================== DIRECT ZONE -> MASTER MODE =====================
   No floor controller on this site. The zone is connected directly to the
   Master bus (USART1) and behaves exactly like a Floor controller that has
   only ONE zone, so Master firmware / PC software need no change.

   Master request : DE <FloorID> 80 A0 00 00 E9          (FloorID = Zone_ID setting)
   Zone reply     : DE <FloorID> 01
                      AA 01 <total> <status x total> <vac> <eng> <err> <nc> 55   (zone packet)
                      <vac_L vac_H> <eng_L eng_H> <flt_L flt_H> <nc_L nc_H>     (floor totals)
                    E9
   ====================================================================== */
#define MASTER_REQ_HEADER   0xDE
#define MASTER_REQ_FOOTER   0xE9
#define DIRECT_ZONE_NUMBER  1      /* zone number inside the virtual floor */

/* Reply packet built after every completed sensor scan. It is sent as soon as
   the master asks for it, instead of waiting for the next scan (3-6 s late).
   Max size: 3 + (3 + 99 + 5) + 8 + 1 = 119 bytes. */
static uint8_t  Zone_Reply_Cache[128];
static uint16_t Zone_Reply_Cache_Len = 0;
static uint32_t Zone_Reply_Cache_Tick = 0;
/* A normal scan cycle is ~3-6 s. If no scan finished for this long, the cached
   data is old: do not send it (master then times out on this floor). */
#define ZONE_CACHE_MAX_AGE_MS   20000U

static void Build_Zone_Reply(uint8_t floor_id,uint8_t total,SensorData *sensors,uint8_t diseng,uint8_t eng,uint8_t error,uint8_t nocom )
{
    uint8_t *buff = Zone_Reply_Cache;
    uint16_t idx = 0;

    if (total > MAX_SENSORS)
        total = MAX_SENSORS;

    /* ---- Floor header (what the Master expects) ---- */
    buff[idx++] = MASTER_REQ_HEADER;
    buff[idx++] = floor_id;
    buff[idx++] = 1;                    /* Total_Zone = 1 */

    /* ---- Zone packet (same format a floor forwards to the master) ---- */
    buff[idx++] = 0xAA;
    buff[idx++] = DIRECT_ZONE_NUMBER;
    buff[idx++] = total;

    /* DATA: one byte per sensor ID */
    for (uint8_t expected_id = 1; expected_id <= total; expected_id++)
    {
        uint8_t found = 0;

        for (uint8_t i = 0; i < total; i++)
        {
            if (sensors[i].device_id == expected_id)
            {
                buff[idx++] = sensors[i].data;  // ✅ send actual data
                found = 1;
                break;
            }
        }

        /* If ID skipped → send NOCOM (4) */
        if (!found)
        {
            buff[idx++] = 4;
        }
    }

    /* Zone footer */
    buff[idx++] = diseng;
    buff[idx++] = eng;
    buff[idx++] = error;
    buff[idx++] = nocom;
    buff[idx++] = 0x55;

    /* ---- Floor totals, little-endian uint16 (Master reads len-9 .. len-2) ---- */
    buff[idx++] = diseng;  buff[idx++] = 0;     /* vacant  */
    buff[idx++] = eng;     buff[idx++] = 0;     /* engaged */
    buff[idx++] = error;   buff[idx++] = 0;     /* faulty  */
    buff[idx++] = nocom;   buff[idx++] = 0;     /* nocomm  */

    buff[idx++] = MASTER_REQ_FOOTER;

    Zone_Reply_Cache_Len = idx;
    Zone_Reply_Cache_Tick = HAL_GetTick();
}

/* Send the last completed scan to the master if it has asked for it. */
static void Zone_Reply_Task(void)
{
    if (!FL.Flag.DATA_REQUEST || Zone_Reply_Cache_Len == 0)
        return;                     /* no request, or first scan not finished yet */

    FL.Flag.DATA_REQUEST = 0;
    if ((HAL_GetTick() - Zone_Reply_Cache_Tick) > ZONE_CACHE_MAX_AGE_MS)
        return;                     /* scan stopped: never send stale data */
    memcpy(Zone_Reply_Last, Zone_Reply_Cache, Zone_Reply_Cache_Len);
    Zone_Reply_Last_Length = Zone_Reply_Cache_Len;
    if (HAL_UART_Transmit(&huart1, Zone_Reply_Cache, Zone_Reply_Cache_Len, 0xFFFF) == HAL_OK)
        Zone_Reply_Count++;
    else
        Zone_Reply_Error_Count++;
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_I2C1_Init();
  MX_I2C3_Init();
  MX_TIM3_Init();
  MX_UART4_Init();
  MX_USART1_UART_Init();
  MX_USART2_UART_Init();
  /* USER CODE BEGIN 2 */
  DWT_Init();
  lcd.begin(20, 4);
  lcd.backlight();
  lcd.clear();
  //UART 4 is for sensor // uart 2 for display // uart 1 for main controller//
//  HAL_UART_Receive_IT(&huart4,RxData,MAX_DATA_LEN);

  HAL_TIM_Base_Start_IT(&htim3);
  LCD_ShowInitScreen();
  for(uint8_t i = 1; i <= 6; i++)
  {
      LCD_InitDots(i);
      HAL_Delay(700);   // 👈 slow increase (adjust speed)
  }
  Read_data();
  HAL_UARTEx_ReceiveToIdle_IT(&huart4,RxData,20);
  HAL_UARTEx_ReceiveToIdle_IT(&huart1,Zone_rx,20);
  flag1=1;
  Watchdog_Start();          /* from here on a stuck firmware resets itself */
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */

  while (1)
  {
	  WDT_KICK();
	  Zone_Reply_Task();
	  LCD_I2C_Recover();
	  keyprocess();
	  switch(DisMenu)
	 	 	  {
	 			case MIAN_PAGE:
//	 				LCD_Show(total, eng, diseng, error, nocom);
	 			    break;
	 			case ENTER_PASSWORD:
	 				SetPSW();
	 				break;
	 			case SET_ZONE_ID:
	 				setZoneID();
	 				break;
	 			case  SET_NUMBER_OF_DISPLAY:
	 				SetNumber_of_Display();
	 				break;
	 			case SET_DISPLAY_CONFIG:
	 				SetDisplay_Config();
	 				break;
	 			case SET_TOTAL_SENSOR:
	 				SetTotal_Sensor();
	 				break;
	 	 	  }
	  if(flag1)
	  {
		  send_scan_to_all_devices();
		  timer1=0;
		  flag1=0;
	  }
		  if((timer2>1)&&(flag2))
		  {
			  for (int i = 0; i <= Total_Sensor*4 - 4; )
			  {
					  if (RxData6[i] == 0xF5)
					  {
						  unsigned char device_id = RxData6[i + 1];
						  unsigned char data = RxData6[i + 2];
						  unsigned char end_byte = RxData6[i + 3];
						  unsigned char checksum=0x3^0xF5;
						  checksum ^= device_id;
						  checksum^=data;
	 //		              if (end_byte == (0xF4 + device_id))
						  if (end_byte ==checksum)
						  {
							  Sensor_Parsed_Frame_Count++;
							  Sensor_Parsed_Last_ID = device_id;
							  Sensor_Parsed_Last_Status = data;
							  // Valid frame found
							  if (sensor_index < Total_Sensor && sensor_index < MAX_SENSORS)
							  {
								  sensors[sensor_index].device_id = device_id;
								  sensors[sensor_index].data = data;
								  sensor_index++;
							  }
							  i += 4;  // Skip past the full frame
						  }
						  else
						  {
							  i++;  // Invalid frame, move one byte
						  }
					  }
					  else
					  {
						  i++;  // Not a frame start, move one byte
					  }
				  }
				  Update_All_Displays();
				  for (int i = 0; i < Total_Sensor; i++)
				  {
					  switch (sensors[i].data) {
						  case 0x01:
							  eng++;
							  break;
						  case 0x02:
							  diseng++;
							  break;
						  case 0x03:
							  error++;
							  break;
						  default:
							  nocom++;
							  break;
					  }
				  }
//					char maintx[100];
//					char lcdtx[100];
//					char clear[20];
					 total = eng + diseng + error + nocom;
//					 void LCD_Show(uint8_t TS,uint8_t TD,uint8_t TV,uint8_t TO,uint8_t EN,uint8_t DS)
					/* TO is total occupied sensors: sensor status 0x01 increments eng. */
					const uint8_t total_occupied = (uint8_t)eng;
					LCD_Show(Total_Sensor, Number_of_display, diseng, total_occupied,
					        error + nocom, diseng + error + nocom);
//					snprintf(maintx, sizeof(maintx), "AA01%02d%02d%02d%02d%02dFF", total, eng, diseng, error, nocom);
//					snprintf(lcdtx, sizeof(lcdtx), "|AA|01|%02d|%02d|%02d|%02d|55|", total, eng, diseng, error); //|C|1|4|1|30-0-#u#R9|
//					snprintf(clear, sizeof(clear), "|C|1|6|"); //|C|1|4|1|30-0-#u#R9|
//					snprintf(lcdtx, sizeof(lcdtx), "|C|1|4|1|28-0-#u#G%d|", diseng); //|C|1|4|1|30-0-#u#R9|
//
//
//					HAL_UART_Transmit(&huart1, (uint8_t*)maintx, strlen(maintx),0xFFFF);
//					HAL_UART_Transmit(&huart2, (uint8_t*)clear, strlen(clear),0xFFFF);
//					HAL_Delay(250);
//					HAL_UART_Transmit(&huart2, (uint8_t*)lcdtx, strlen(lcdtx),0xFFFF);

					/* Store this scan's result; it is sent by Zone_Reply_Task(). */
					Build_Zone_Reply(Zone_ID, total, sensors, diseng, eng, error, nocom);



					flag1=0;			// to trigger send request
					timer1=0;
					timer2=0;
					flag2=0;
					rx6_wr = 0;
					sensor_index=0;			//total get sensor
					memset(sensors, 0, sizeof(sensors));
					memset(RxData6, 0, MAX_DATA_LEN);
					eng = 0;
					diseng = 0;
					error = 0;
					nocom = 0;
					total=0;
		  }
	  cnt++;
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 12;
  RCC_OscInitStruct.PLL.PLLN = 240;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLRCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 400000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief I2C3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C3_Init(void)
{

  /* USER CODE BEGIN I2C3_Init 0 */

  /* USER CODE END I2C3_Init 0 */

  /* USER CODE BEGIN I2C3_Init 1 */

  /* USER CODE END I2C3_Init 1 */
  hi2c3.Instance = I2C3;
  hi2c3.Init.ClockSpeed = 400000;
  hi2c3.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c3.Init.OwnAddress1 = 0;
  hi2c3.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c3.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c3.Init.OwnAddress2 = 0;
  hi2c3.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c3.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C3_Init 2 */

  /* USER CODE END I2C3_Init 2 */

}

/**
  * @brief TIM3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM3_Init(void)
{

  /* USER CODE BEGIN TIM3_Init 0 */

  /* USER CODE END TIM3_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM3_Init 1 */

  /* USER CODE END TIM3_Init 1 */
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 62499;
  htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim3.Init.Period = 1439;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim3, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM3_Init 2 */

  /* USER CODE END TIM3_Init 2 */

}

/**
  * @brief UART4 Initialization Function
  * @param None
  * @retval None
  */
static void MX_UART4_Init(void)
{

  /* USER CODE BEGIN UART4_Init 0 */

  /* USER CODE END UART4_Init 0 */

  /* USER CODE BEGIN UART4_Init 1 */

  /* USER CODE END UART4_Init 1 */
  huart4.Instance = UART4;
  huart4.Init.BaudRate = 9600;
  huart4.Init.WordLength = UART_WORDLENGTH_8B;
  huart4.Init.StopBits = UART_STOPBITS_1;
  huart4.Init.Parity = UART_PARITY_NONE;
  huart4.Init.Mode = UART_MODE_TX_RX;
  huart4.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart4.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart4) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN UART4_Init 2 */

  /* USER CODE END UART4_Init 2 */

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 9600;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 9600;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream6_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream6_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream6_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin : DN_KEY_Pin */
  GPIO_InitStruct.Pin = DN_KEY_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(DN_KEY_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : UP_KEY_Pin ENT_KEY_Pin SFT_KEY_Pin */
  GPIO_InitStruct.Pin = UP_KEY_Pin|ENT_KEY_Pin|SFT_KEY_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  /* Keys are active-low: internal pull-ups so an open/noisy input can never
     read as "pressed" (harmless if the board also has external pull-ups). */
  GPIO_InitStruct.Pin = DN_KEY_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(DN_KEY_GPIO_Port, &GPIO_InitStruct);

  GPIO_InitStruct.Pin = UP_KEY_Pin|ENT_KEY_Pin|SFT_KEY_Pin;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
//void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
static void Process_Zone_Request_Bytes(const uint8_t *data, uint16_t length)
{
    for (uint16_t i = 0; i < length; i++)
    {
        uint8_t byte = data[i];

        if (zone_request_frame_len == 0)
        {
            if (byte == MASTER_REQ_HEADER)
            {
                zone_request_frame[0] = byte;
                zone_request_frame_len = 1;
            }
            continue;
        }

        zone_request_frame[zone_request_frame_len++] = byte;
        if (zone_request_frame_len == sizeof(zone_request_frame))
        {
            /* Master poll: DE <FloorID> 80 A0 00 00 E9 */
            if (zone_request_frame[0] == MASTER_REQ_HEADER &&
                zone_request_frame[1] == (uint8_t)Zone_ID &&
                zone_request_frame[2] == 0x80 &&
                zone_request_frame[3] == 0xA0 &&
                zone_request_frame[4] == 0x00 &&
                zone_request_frame[5] == 0x00 &&
                zone_request_frame[6] == MASTER_REQ_FOOTER)
            {
                memcpy(Zone_Request_Last, zone_request_frame, sizeof(Zone_Request_Last));
                Zone_Request_Count++;
                FL.Flag.DATA_REQUEST = 1;
            }

            /* Resynchronize if another frame header arrived inside this chunk. */
            uint8_t remaining = 0;
            for (uint8_t start = 1; start < sizeof(zone_request_frame); start++)
            {
                if (zone_request_frame[start] == MASTER_REQ_HEADER)
                {
                    remaining = (uint8_t)(sizeof(zone_request_frame) - start);
                    memmove(zone_request_frame, &zone_request_frame[start], remaining);
                    break;
                }
            }
            zone_request_frame_len = remaining;
        }
    }
}

void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{

//    if(huart->Instance==UART4)
//   	{
////    	HAL_UARTEx_ReceiveToIdle_IT(&huart4,RxData,10);
//    	HAL_UART_Receive_IT(&huart4, RxData6, MAX_DATA_LEN);
////    	HAL_UART_Transmit(&huart4, RxData6,6,0xFFFF);
//
//   	}
	if (huart->Instance == UART4)
	    {
	        uint16_t len = Size;
	        Sensor_Rx_Event_Count++;
	        Sensor_Rx_Last_Length = (len > sizeof(Sensor_Rx_Last)) ? sizeof(Sensor_Rx_Last) : len;
	        memset(Sensor_Rx_Last, 0, sizeof(Sensor_Rx_Last));
	        memcpy(Sensor_Rx_Last, RxData, Sensor_Rx_Last_Length);

	        /* Validate IDLE packet */
	        if ((len >= 4) && (RxData[0] == 0xF5))
	        {
	            Sensor_Rx_F5_Packet_Count++;
	            for (uint16_t i = 0; i < len; i++)
	            {
	                RxData6[rx6_wr++] = RxData[i];

	                if (rx6_wr >= MAX_DATA_LEN)
	                    rx6_wr = 0;   // 🔁 rollover using YOUR buffer
	            }

	            rx6_len = len;   // store packet length
	        }

	        /* Restart RX */
	        HAL_UARTEx_ReceiveToIdle_IT(&huart4, RxData, 20);
	    }
	if (huart->Instance == USART1)
	{
	    if (Size > 0)
	        Process_Zone_Request_Bytes(Zone_rx, Size);

	    /* Restart RX */
	    memset(Zone_rx, 0, sizeof(Zone_rx));
	    HAL_UARTEx_ReceiveToIdle_IT(&huart1,Zone_rx,20);
	}
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1)
    {
        Zone_Rx_Error_Count++;
        zone_request_frame_len = 0;
        memset(Zone_rx, 0, sizeof(Zone_rx));

        if (huart->RxState == HAL_UART_STATE_READY &&
            HAL_UARTEx_ReceiveToIdle_IT(&huart1, Zone_rx, sizeof(Zone_rx)) != HAL_OK)
            Zone_Rx_Rearm_Fail_Count++;
    }
    else if (huart->Instance == UART4)
    {
		Sensor_Rx_Error_Count++;
        memset(RxData, 0, sizeof(RxData));
        if (huart->RxState == HAL_UART_STATE_READY)
            HAL_UARTEx_ReceiveToIdle_IT(&huart4, RxData, sizeof(RxData));
    }
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* htim)
{
	timer1++;
	timer2++;
	if (timer1>2)			//Every 30 sec timer1 will reset and send max sensor requests////
	{
		flag1=1;
	}
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
