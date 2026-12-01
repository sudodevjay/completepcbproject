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
extern char Master_ID,Number_of_Display,Total_Floor;

unsigned char Master_rx[20] = {}; // this is buffer to recive request packet from Master controller
#define ZONE_RX_BUF_SIZE   256
#define MASTER_TX_SIZE    5000

unsigned char Zone_rx[ZONE_RX_BUF_SIZE];// this buffer is to recive data packet from Zone controller
unsigned char Master_tx[MASTER_TX_SIZE]; //this is a buffer which hold all zone data to send master
uint8_t Master_response[5000]={0};
volatile uint16_t Master_tx_idx = 0;
volatile uint16_t Current_Floor = 0;
static uint16_t idx;
/* Floor totals */
volatile uint32_t Master_Total_Vacant  = 0;
volatile uint32_t Master_Total_Vacant_Copy  = 0;
volatile uint32_t Master_Total_Engaged = 0;
volatile uint32_t Master_Total_Faulty  = 0;
volatile uint32_t Master_Total_NoComm  = 0;
char timer1=0,timer2=0;
volatile uint8_t scan_pause = 0;
static uint32_t last_update = 0;
static uint32_t last_display_refresh = 0;
static uint8_t display_refresh_pending = 1;
char flg=0;

typedef struct
{
    uint8_t ID;
    uint16_t vacant;
    uint16_t engaged;
    uint16_t faulty;
    uint16_t nocomm;
} FloorStats_t;

FloorStats_t Floor_stats[100];

/* Floor no-communication tracking (FN on LCD). A floor is counted as
   no-communication after FLOOR_MAX_MISS consecutive request timeouts;
   any valid reply resets its counter. */
#define FLOOR_MAX_MISS     3
static volatile uint8_t Floor_Miss[101];
//char flg=0;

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

void LCD_Show(uint8_t TZ, uint8_t TD, uint32_t TV, uint32_t TO,
              uint32_t NC, uint32_t FN)
{
    char buf[21];

    if (DWT_ELAPSED(last_update) > 1000) // 1s update
    {
        if (flg == 0)
        {
            lcd.clear();
            lcd.setCursor(0, 0);
            lcd.print("   HOUSTON SYSTEM   ");
            lcd.setCursor(0, 1);
            lcd.print("********************");
            flg = 1;
        }
    }

    /* -------- Line 3 -------- */
    lcd.setCursor(0, 2);
    lcd.print("                    ");
    lcd.setCursor(0, 2);
    snprintf(buf, sizeof(buf),
             "TF=%02u TD=%02u TV=%02lu",
             (unsigned int)TZ, (unsigned int)TD, (unsigned long)TV);
    lcd.print(buf);

    /* -------- Line 4 -------- */
    lcd.setCursor(0, 3);
    lcd.print("                    ");
    lcd.setCursor(0, 3);
    snprintf(buf, sizeof(buf),
             "TO=%02lu NC=%02lu FN=%02lu",
             (unsigned long)TO, (unsigned long)NC,
             (unsigned long)FN);
    lcd.print(buf);
}

//void Update_All_Displays(void)
//{
//	if(Master_Total_Vacant_Copy!=Master_Total_Vacant)
//	{
//			Master_Total_Vacant_Copy=Master_Total_Vacant;
//		char txbuf[64];
//		char clearbuf[16];
//
//		for (uint8_t d = 0; d < Number_of_Display; d++)
//		{
//			/* ---------- SELECT MODE STRING ---------- */
//			const char *mode_str;
//			switch (Displays[d].mode)
//			{
//				case 1: mode_str = "#u#"; break;
//				case 2: mode_str = "#d#"; break;
//				case 3: mode_str = "#r#"; break;
//				case 4: mode_str = "#l#"; break;
//				default: mode_str = "#u#"; break;
//			}
//
//			/* ---------- SELECT COLOR ---------- */
//			char color_char = 'R';
//			if (Displays[d].color == 2) color_char = 'G';
//			else if (Displays[d].color == 3) color_char = 'B';
//
//			/* ---------- CLEAR DISPLAY ---------- */
//			snprintf(clearbuf, sizeof(clearbuf),
//					 "|C|%d|6|",
//					 Displays[d].id);
//
//			HAL_UART_Transmit(&huart2,
//							  (uint8_t *)clearbuf,
//							  strlen(clearbuf),
//							  0xFFFF);
//
//			HAL_Delay(300);   // display clear delay
//
//			/* ---------- BUILD DISPLAY COMMAND ---------- */
//			snprintf(txbuf, sizeof(txbuf),
//					 "|C|%d|4|1|28-0-%s%c%lu|",
//					 Displays[d].id,
//					 mode_str,
//					 color_char,
//					 (unsigned long)Master_Total_Vacant_Copy);
//
//			/* ---------- SEND TO DISPLAY ---------- */
//			HAL_UART_Transmit(&huart2,
//							  (uint8_t *)txbuf,
//							  strlen(txbuf),
//							  0xFFFF);
//
//			HAL_Delay(20);   // gap between displays
//		}
//	}
//}
void Update_All_Displays(uint32_t vacant_total)
{
    char txbuf[64];
    char clearbuf[16];

    for (uint8_t d = 0; d < Number_of_Display && d < MAX_DISPLAY; d++)
    {
        uint8_t display_id = Displays[d].id;

        if (display_id == 0 || display_id > 9)
            continue;

        /* ---------- SELECT MODE ---------- */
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

        /* ---------- SELECT COLOR ---------- */
        char color_char = 'R';
        if (Displays[d].color == 2) color_char = 'G';
        else if (Displays[d].color == 3) color_char = 'B';

        /* ---------- CLEAR DISPLAY ---------- */
        snprintf(clearbuf, sizeof(clearbuf),
                 "|C|%d|6|",
                 display_id);

        HAL_UART_Transmit(&huart2,
                          (uint8_t *)clearbuf,
                          strlen(clearbuf),
                          0xFFFF);

        HAL_Delay(300);

        /* ---------- BUILD DISPLAY COMMAND ---------- */
        if (Displays[d].mode == 0)
        {
            /* Plain numeric text: omit both the arrow token and color letter. */
            snprintf(txbuf, sizeof(txbuf),
                     "|C|%d|4|1|28-0-%03u|",
                     display_id,
                     (unsigned int)vacant_total);
        }
        else
        {
            snprintf(txbuf, sizeof(txbuf),
                     "|C|%d|4|1|28-0-%s%c%02u|",
                     display_id,
                     mode_str,
                     color_char,
                     (unsigned int)vacant_total);
        }

        /* ---------- SEND ---------- */
        HAL_UART_Transmit(&huart2,
                          (uint8_t *)txbuf,
                          strlen(txbuf),
                          0xFFFF);

        HAL_Delay(20);
    }
}
void Zone_Request_Task(void)
{

    if (FL.Flag.Zone_request == 1)
    {
        uint8_t tx_frame[7];

        tx_frame[0] = 0xDE;
        tx_frame[1] = Current_Floor;
        tx_frame[2] = 0x80;
        tx_frame[3] = 0xA0;
        tx_frame[4] = 0x00;
        tx_frame[5] = 0x00;
        tx_frame[6] = 0xE9;

        HAL_Delay(10);   // ✅ small inter-request gap
        HAL_UART_Transmit(&huart4, tx_frame, 7, 100);

        /* Clear request flag */
        FL.Flag.Zone_request = 0;
        timer1=0;
        /* Increment zone */
//        Current_Floor++;
//        if (Current_Floor > Total_Floor)
//        {
//            Current_Floor = 1;
//        }
    }
}
void Flush_All_Data(void)
{
    memset(Master_tx, 0, MASTER_TX_SIZE);

    Master_Total_Vacant  = 0;
    Master_Total_Engaged = 0;
    Master_Total_Faulty  = 0;
    Master_Total_NoComm  = 0;
    Master_tx_idx=0;
    FL.Flag.Display_request = 0;
}

void Build_Master_Response(void)
{
	memset(Master_response, 0, sizeof(Master_response));
	idx=0;
    Master_response[idx++] = 0xF4;
    Master_response[idx++] = Master_ID;
    Master_response[idx++] = Total_Floor;

    /* Copy entire Master_tx buffer */
    memcpy(&Master_response[idx], Master_tx, Master_tx_idx);
    idx += Master_tx_idx;

    /* Append totals (little-endian, 16-bit) */
    Master_response[idx++] = (uint8_t)(Master_Total_Vacant);
    Master_response[idx++] = (uint8_t)(Master_Total_Vacant >> 8);

    Master_response[idx++] = (uint8_t)(Master_Total_Engaged);
    Master_response[idx++] = (uint8_t)(Master_Total_Engaged >> 8);

    Master_response[idx++] = (uint8_t)(Master_Total_Faulty);
    Master_response[idx++] = (uint8_t)(Master_Total_Faulty >> 8);

    Master_response[idx++] = (uint8_t)(Master_Total_NoComm);
    Master_response[idx++] = (uint8_t)(Master_Total_NoComm >> 8);

    Master_response[idx++] = 0xD1;

    /* idx now holds total response length */
    HAL_UART_Transmit(&huart1,(uint8_t *)Master_response,idx,0xFFFF);
}
void format_fixed(char *buf, long value, int width, int dp)
{
    long abs_val = (value < 0) ? -value : value;

    // Keep only required digits
    long divisor = 1;
    for (int i = 0; i < width; i++) divisor *= 10;
    abs_val = abs_val % divisor;

    // Split integer and decimal parts
    long int_part = abs_val;
    long frac_part = 0;

    if (dp > 0) {
        long dp_div = 1;
        for (int i = 0; i < dp; i++) dp_div *= 10;

        frac_part = abs_val % dp_div;
        int_part  = abs_val / dp_div;
    }

    // Format string
    if (dp > 0) {
        snprintf(buf, 20, "%s%ld.%0*ld",
                 (value < 0) ? "-" : "",
                 int_part,
                 dp,
                 frac_part);
    } else {
        snprintf(buf, 20, "%s%ld",
                 (value < 0) ? "-" : "",
                 int_part);
    }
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
  //UART 4 is for Zone // uart 2 for display // uart 1 for Master controller//
  HAL_UARTEx_ReceiveToIdle_IT(&huart4,Zone_rx,ZONE_RX_BUF_SIZE);
  HAL_UARTEx_ReceiveToIdle_IT(&huart1,Master_rx,20);
  HAL_TIM_Base_Start_IT(&htim3);
  LCD_ShowInitScreen();
  for(uint8_t i = 1; i <= 6; i++)
  {
      LCD_InitDots(i);
      HAL_Delay(700);   // 👈 slow increase (adjust speed)
  }

//  char buf[20];
//  lcd.setCursor(0,0);
//  format_fixed(buf, -987654321, 7, 3);
//  lcd.print(buf);
  Read_data();
//  Current_Floor = 1;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */

  while (1)
  {

	  keyprocess();
	  switch(DisMenu)
	 	 	  {
	 			case MIAN_PAGE:
//	 				LCD_Show(total, eng, diseng, error, nocom);
	 			    break;
	 			case ENTER_PASSWORD:
	 				SetPSW();
	 				break;
	 			case SET_Master_ID:
	 				setFloorID();
	 				break;
	 			case  SET_NUMBER_OF_DISPLAY:
	 				set_no_Display();
	 				break;
	 			case SET_DISPLAY_CONFIG:
	 				SetDisplay_Config();
	 				break;
	 			case SET_Total_Floor:
	 				SetTotal_Floor();
	 				break;
	 	 	  }
	  if (!FL.Flag.Display_request)
	  {
	      Zone_Request_Task();
	  }
	  else
	  {
	      Build_Master_Response();
	      Flush_All_Data();
	  }

	  /* Refresh from the latest received floor snapshots, even mid-scan. */
	  if (display_refresh_pending ||
	      (HAL_GetTick() - last_display_refresh >= 10000U))
	  {
	      uint32_t total_vacant = 0;
	      uint32_t total_engaged = 0;
	      uint32_t total_faulty = 0;
	      uint32_t total_nocomm = 0;
	      uint32_t floor_nocomm = 0;   /* floors in no-communication (FN) */

	      for (uint8_t floor = 0; floor < Total_Floor && floor < 100; floor++)
	      {
	          if (Floor_Miss[floor + 1] >= FLOOR_MAX_MISS)
	              floor_nocomm++;

	          if (Floor_stats[floor].ID == (uint8_t)(floor + 1))
	          {
	              total_vacant += Floor_stats[floor].vacant;
	              total_engaged += Floor_stats[floor].engaged;
	              total_faulty += Floor_stats[floor].faulty;
	              total_nocomm += Floor_stats[floor].nocomm;
	          }
	      }

	      LCD_Show(Total_Floor, Number_of_Display, total_vacant,
	               total_engaged, total_nocomm,
	               floor_nocomm);
      Update_All_Displays(total_vacant);
	      last_display_refresh = HAL_GetTick();
	      display_refresh_pending = 0;
	  }
//	if( FL.Flag.Master_request)
//	{
//		HAL_UART_Transmit(&huart1,(uint8_t *)Master_response,idx,0xFFFF);
//		 FL.Flag.Master_request=0;
//	}
//	  if(flag1)
//	  {
//		  send_scan_to_all_devices();
//		  timer1=0;
//		  flag1=0;
//	  }
//		  if((timer2>1)&&(flag2))
//		  {
//
//			  Update_All_Displays();
//			  total = eng + diseng + error + nocom;
//			  LCD_Show( Total_Floor,Number_of_Display, diseng, eng, error+nocom, diseng+error+nocom);
//				if(FL.Flag.DATA_REQUEST)
//				{
//					Send_Zone_Reply(&huart1,
//							Master_ID,
//							total,
//							sensors,diseng,eng,error,nocom);
//					FL.Flag.DATA_REQUEST=0;
//				}
//
//					flag1=0;			// to trigger send request
//					timer1=0;
//					timer2=0;
//					flag2=0;
//					rx6_wr = 0;
//					sensor_index=0;			//total get sensor
//					memset(sensors, 0, sizeof(sensors));
//					memset(Zone_rx6, 0, MAX_DATA_LEN);
//					eng = 0;
//					diseng = 0;
//					error = 0;
//					nocom = 0;
//					total=0;
//		  }
//	  cnt++;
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

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
//void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t Size)
{

	if (huart->Instance == UART4)
	    {
	        uint16_t len = Size;

            if ((len >= 12) &&
	            (Zone_rx[0] == 0xDE) &&
			     Zone_rx[1]==Current_Floor&&
	            (Zone_rx[len - 1] == 0xE9))
	        {
            /* Preserve zone data only when it fits in the master response buffer. */
            if ((uint32_t)Master_tx_idx + len <= MASTER_TX_SIZE)
            {
                memcpy(&Master_tx[Master_tx_idx], Zone_rx, len);
                Master_tx_idx += len;
            }

	            /* Extract floor totals */
				/* Floor sends each total as little-endian uint16, before 0xE9. */
				uint16_t vacant  = (uint16_t)Zone_rx[len - 9] |
				                   ((uint16_t)Zone_rx[len - 8] << 8);
				uint16_t engaged = (uint16_t)Zone_rx[len - 7] |
				                   ((uint16_t)Zone_rx[len - 6] << 8);
				uint16_t faulty  = (uint16_t)Zone_rx[len - 5] |
				                   ((uint16_t)Zone_rx[len - 4] << 8);
				uint16_t nocomm  = (uint16_t)Zone_rx[len - 3] |
				                   ((uint16_t)Zone_rx[len - 2] << 8);

				Master_Total_Vacant  += vacant;
				Master_Total_Engaged += engaged;
				Master_Total_Faulty  += faulty;
				Master_Total_NoComm  += nocomm;

				/* Store floor display data */
				if (Current_Floor >= 1 && Current_Floor <= 100)
				{
				    Floor_stats[Current_Floor - 1].ID = Current_Floor;
				    Floor_stats[Current_Floor - 1].vacant = vacant;
				    Floor_stats[Current_Floor - 1].engaged = engaged;
				    Floor_stats[Current_Floor - 1].faulty = faulty;
				    Floor_stats[Current_Floor - 1].nocomm = nocomm;
				    Floor_Miss[Current_Floor] = 0;   /* floor communicating */
				}
	            FL.Flag.Zone_request=1;
	            timer1=0;
	            Current_Floor++;
				if (Current_Floor > Total_Floor){
					Current_Floor = 1;
					FL.Flag.Display_request=1;
					scan_pause = 1;
					FL.Flag.Zone_request = 0;
				}
	        }

	        /* Clear RX buffer */
	        memset(Zone_rx, 0, sizeof(Zone_rx));
	        /* Restart RX */
	        HAL_UARTEx_ReceiveToIdle_IT(&huart4, Zone_rx, ZONE_RX_BUF_SIZE);
	    }
	if (huart->Instance == USART1)
	{
	    uint16_t len = Size;

	    /* Validate packet length */
//	    if ((len == 7 && Master_rx[0] == 0xDE && Master_rx[1] == Master_ID && Master_rx[2] == 0x80 && Master_rx[3] == 0xA0 && Master_rx[6] == 0xE9))
//	        FL.Flag.Master_request = 1;

	    /* Restart RX */
	    HAL_UARTEx_ReceiveToIdle_IT(&huart1,Master_rx,20);
	}
}
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef* htim)
{
	//	timer2++;
	if(!FL.Flag.Zone_request)timer1++;
	if (timer1>=10)			// 10 second response timeout / scan interval
	{
		timer1 = 0;
		if (scan_pause)
		{
			scan_pause = 0;
			FL.Flag.Zone_request = 1; // start next scan after 10 seconds
		}
		else
		{
			/* No reply from this floor within timeout */
			if (Current_Floor >= 1 && Current_Floor <= 100 &&
			    Floor_Miss[Current_Floor] < 255)
				Floor_Miss[Current_Floor]++;
			Current_Floor++;
			if (Current_Floor > Total_Floor)
			{
				Current_Floor = 1;
				FL.Flag.Display_request = 1;
				scan_pause = 1;
			}
			else
			{
				FL.Flag.Zone_request = 1; // continue to next floor after timeout
			}
		}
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
