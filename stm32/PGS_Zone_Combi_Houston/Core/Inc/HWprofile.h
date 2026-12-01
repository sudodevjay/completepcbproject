/*
 * HWprofile.h
 *
 *  Created on: Jan 24, 2026
 *      Author: Houston
 */

#ifndef INC_HWPROFILE_H_
#define INC_HWPROFILE_H_


//#define MAX_SENSORS 99
//extern SensorData sensors[MAX_SENSORS];

#define KEY_UP_RAW()   (HAL_GPIO_ReadPin(UP_KEY_GPIO_Port,  UP_KEY_Pin)  == GPIO_PIN_RESET)
#define KEY_DN_RAW()   (HAL_GPIO_ReadPin(DN_KEY_GPIO_Port,  DN_KEY_Pin)  == GPIO_PIN_RESET)
#define KEY_SFT_RAW()  (HAL_GPIO_ReadPin(SFT_KEY_GPIO_Port, SFT_KEY_Pin) == GPIO_PIN_RESET)
#define KEY_ENT_RAW()  (HAL_GPIO_ReadPin(ENT_KEY_GPIO_Port, ENT_KEY_Pin) == GPIO_PIN_RESET)

#define K_RLS   0x00
#define K_INC   0x02    // UP
#define K_DEC   0x04    // DOWN
#define K_ESC   0x06    // SHIFT
#define K_ENT   0x08    // ENTER
union{
    struct{
    	unsigned Settings:1;
       unsigned Wait4KRLS:1;
//       unsigned Flg_RESET4:1;

    }Flag;
    unsigned char Flags;
}KEY;
volatile union{			/* written from the UART interrupt → volatile */
    struct{
    	unsigned DATA_REQUEST:1;

    }Flag;
    unsigned char Flags;
}FL;
char keystt=0;

/* Independent watchdog refresh. Harmless if the watchdog is not started yet. */
#define WDT_KICK()   (IWDG->KR = 0xAAAAU)

/* Settings menu: return to main page if no key is pressed for this long. */
#define MENU_IDLE_TIMEOUT_MS   30000U
uint8_t Menu_Timeout = 0;

typedef struct
{
    uint8_t id;             // Display ID
    uint8_t mode;           // Display mode
    uint8_t color;          // Display color
    uint8_t sensor_start;   // Sensor start index
    uint8_t sensor_stop;    // Sensor stop index
} DISPLAY_t;

char Zone_ID=0,Number_of_display=0,Total_Sensor=0;
#define MAX_DISPLAY 9
DISPLAY_t Displays[MAX_DISPLAY];

char DisMenu=10;
#define PASSWORD  				6669	// same password as Floor / Master / Zone Combi
#define ENTER_PASSWORD 			9
#define MIAN_PAGE   			10
#define SET_ZONE_ID     		11
#define SET_NUMBER_OF_DISPLAY   12
#define SET_DISPLAY_SETTING     13
#define SET_DISPLAY_CONFIG		14
#define SET_TOTAL_SENSOR		15


const char* mode_to_str(uint8_t mode)
{
    switch (mode)
    {
        case 0: return "";
        case 1: return "#u#";
        case 2: return "#d#";
        case 3: return "#l#";
        case 4: return "#r#";
        default: return "";
    }
}
char color_to_char(uint8_t color)
{
    switch (color)
    {
        case 1: return 'R';
        case 2: return 'G';
        case 3: return 'B';
        default: return 'R';
    }
}

#endif /* INC_HWPROFILE_H_ */
