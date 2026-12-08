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
#include "app_bluenrg_ms.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
extern SPI_HandleTypeDef hspi1;
#define LPS22HB_ADDR  (0x5D << 1)
#define HTS221_ADDR   (0x5F << 1)
#define HM3301_ADDR   (0x40 << 1)
#define SHARP_W       400
#define SHARP_H       240
#define SHARP_BPL     (SHARP_W / 8)
#define NEOPIXEL_COUNT 8
#define VL53_ADDR    (0x29 << 1)
#define DIST_MIN_MM  50
#define DIST_MAX_MM  500
#define LED_DIN_PORT   LED_DIN_GPIO_Port
#define LIS3MDL_ADDR  (0x1E << 1)
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;

DFSDM_Filter_HandleTypeDef hdfsdm1_filter0;
DFSDM_Channel_HandleTypeDef hdfsdm1_channel2;

I2C_HandleTypeDef hi2c1;
I2C_HandleTypeDef hi2c2;

SPI_HandleTypeDef hspi1;

TIM_HandleTypeDef htim6;

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */
volatile float pressure_hpa = 0.0f;
volatile float temperature_c = 0.0f;
volatile uint8_t found_address = 0;
volatile HAL_StatusTypeDef test_status = HAL_ERROR;

typedef struct {
  float   h0_rh, h1_rh;
  int16_t h0_out, h1_out;
  float   t0_degc, t1_degc;
  int16_t t0_out, t1_out;
} hts221_cal_t;

static hts221_cal_t hts_cal;
static uint8_t hts_ok = 0;
volatile float humidity_rh = 0.0f;
volatile float temp_hts_c  = 0.0f;

static uint8_t hm_ok = 0;
volatile uint16_t pm1_0 = 0, pm2_5 = 0, pm10 = 0;
volatile int aqi_value = 0;

static uint32_t last_tick = 0;

typedef struct { int temp, humidity, pressure, aqi, mag, sound; } thresholds_t;
thresholds_t thr = {40, 70, 1030, 150, 100, 85};

extern char cmd_line[160];
extern volatile uint8_t cmd_ready;

static uint8_t fb[SHARP_H][SHARP_BPL];
static uint8_t vcom = 0;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_ADC1_Init(void);
static void MX_I2C1_Init(void);
static void MX_I2C2_Init(void);
static void MX_SPI1_Init(void);
static void MX_TIM6_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_DFSDM1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

//---------------------------------Temprerature and Pressure------------------------------------//

static HAL_StatusTypeDef hts221_init(void)
{
  uint8_t who = 0;
  if (HAL_I2C_Mem_Read(&hi2c2, HTS221_ADDR, 0x0F, I2C_MEMADD_SIZE_8BIT, &who, 1, 100) != HAL_OK)
    return HAL_ERROR;
  printf("HTS221 WHO_AM_I = 0x%02X (expect 0xBC)\r\n", who);
  if (who != 0xBC) return HAL_ERROR;

  uint8_t c[16];
  if (HAL_I2C_Mem_Read(&hi2c2, HTS221_ADDR, 0x30 | 0x80, I2C_MEMADD_SIZE_8BIT, c, 16, 100) != HAL_OK)
    return HAL_ERROR;

  hts_cal.h0_rh = c[0] / 2.0f;
  hts_cal.h1_rh = c[1] / 2.0f;

  uint16_t t0_x8 = ((uint16_t)(c[5] & 0x03) << 8) | c[2];
  uint16_t t1_x8 = ((uint16_t)(c[5] & 0x0C) << 6) | c[3];
  hts_cal.t0_degc = t0_x8 / 8.0f;
  hts_cal.t1_degc = t1_x8 / 8.0f;

  hts_cal.h0_out = (int16_t)((c[7]  << 8) | c[6]);
  hts_cal.h1_out = (int16_t)((c[11] << 8) | c[10]);
  hts_cal.t0_out = (int16_t)((c[13] << 8) | c[12]);
  hts_cal.t1_out = (int16_t)((c[15] << 8) | c[14]);

  uint8_t ctrl1 = 0x85;
  return HAL_I2C_Mem_Write(&hi2c2, HTS221_ADDR, 0x20, I2C_MEMADD_SIZE_8BIT, &ctrl1, 1, 100);
}

static HAL_StatusTypeDef hts221_read(void)
{
  uint8_t d[4];
  if (HAL_I2C_Mem_Read(&hi2c2, HTS221_ADDR, 0x28 | 0x80, I2C_MEMADD_SIZE_8BIT, d, 4, 100) != HAL_OK)
    return HAL_ERROR;

  int16_t h_raw = (int16_t)((d[1] << 8) | d[0]);
  int16_t t_raw = (int16_t)((d[3] << 8) | d[2]);

  float h = hts_cal.h0_rh + (float)(h_raw - hts_cal.h0_out) *
            (hts_cal.h1_rh - hts_cal.h0_rh) / (float)(hts_cal.h1_out - hts_cal.h0_out);
  if (h < 0.0f)   h = 0.0f;
  if (h > 100.0f) h = 100.0f;

  float t = hts_cal.t0_degc + (float)(t_raw - hts_cal.t0_out) *
            (hts_cal.t1_degc - hts_cal.t0_degc) / (float)(hts_cal.t1_out - hts_cal.t0_out);

  humidity_rh = h;
  temp_hts_c  = t;
  return HAL_OK;
}

//-------------------------Bluetooth Telemetry--------------------------//

extern void sendData(uint8_t* data_buffer, uint8_t Nb_bytes);
extern volatile uint8_t connected;

static int to_x10(float v)
{
  return (int)(v * 10.0f + (v >= 0.0f ? 0.5f : -0.5f));
}

static void send_telemetry(int temp10, int hum10, int press10, int aqi, int light, int sound)
{
  char buf[64];
  int len = snprintf(buf, sizeof(buf), "%s%d.%d,%s%d.%d,%s%d.%d,%d,%d,%d\n",
      temp10  < 0 ? "-" : "", abs(temp10)  / 10, abs(temp10)  % 10,
      hum10   < 0 ? "-" : "", abs(hum10)   / 10, abs(hum10)   % 10,
      press10 < 0 ? "-" : "", abs(press10) / 10, abs(press10) % 10,
      aqi, light, sound);

  if (len > 0 && connected) {
      for (int i = 0; i < len; i += 20) {
          int n = (len - i > 20) ? 20 : (len - i);
          sendData((uint8_t*)(buf + i), (uint8_t)n);
          HAL_Delay(20);
      }
      printf("sent %d bytes\r\n", len);
  }
}

static int json_int(const char *s, const char *key, int fallback)
{
  char pat[16];
  snprintf(pat, sizeof(pat), "\"%s\":", key);
  const char *p = strstr(s, pat);
  return p ? atoi(p + strlen(pat)) : fallback;
}

static void handle_command(const char *line)
{
  if (line[0] == '{') {
    thr.temp     = json_int(line, "temp",     thr.temp);
    thr.humidity = json_int(line, "humidity", thr.humidity);
    thr.pressure = json_int(line, "pressure", thr.pressure);
    thr.aqi      = json_int(line, "aqi",      thr.aqi);
    thr.mag      = json_int(line, "mag",      thr.mag);
    thr.sound    = json_int(line, "sound",    thr.sound);
    printf("Thresholds: T=%d H=%d P=%d AQI=%d M=%d S=%d\r\n",
           thr.temp, thr.humidity, thr.pressure, thr.aqi, thr.mag, thr.sound);
  } else {
    printf("CMD: %s\r\n", line);
  }
}
//----------------------------------Microphone----------------------------------------------//
volatile float sound_db = 0.0f;

static float mic_measure_db(void)
{
  const int N = 512;
  int64_t sum = 0, sumsq = 0;
  int count = 0;

  for (int i = 0; i < N; i++)
  {
    if (HAL_DFSDM_FilterPollForRegConversion(&hdfsdm1_filter0, 10) != HAL_OK)
      continue;
    uint32_t ch;
    int32_t s = HAL_DFSDM_FilterGetRegularValue(&hdfsdm1_filter0, &ch);
    sum   += s;
    sumsq += (int64_t)s * s;
    count++;
  }
  if (count < 16) return -1.0f;

  double mean = (double)sum / count;
  double var  = (double)sumsq / count - mean * mean;
  if (var < 1.0) var = 1.0;
  float rms = sqrtf((float)var);

  return 120.0f + 20.0f * log10f(rms / 23170.0f);
}

//-------------------------------Air-Quality--------------------------------//

static int pm25_to_aqi(float c)
{
  static const float bp[]  = {0.0f, 9.0f, 35.4f, 55.4f, 125.4f, 225.4f, 325.4f};
  static const int   idx[] = {0, 50, 100, 150, 200, 300, 500};

  if (c >= bp[6]) return 500;
  for (int i = 0; i < 6; i++)
  {
    if (c <= bp[i + 1])
      return (int)(idx[i] + (c - bp[i]) * (idx[i + 1] - idx[i]) / (bp[i + 1] - bp[i]) + 0.5f);
  }
  return 500;
}

static HAL_StatusTypeDef hm3301_init(void)
{
  uint8_t cmd = 0x88;
  return HAL_I2C_Master_Transmit(&hi2c1, HM3301_ADDR, &cmd, 1, 100);
}

static HAL_StatusTypeDef hm3301_read(void)
{
  uint8_t d[29];
  if (HAL_I2C_Master_Receive(&hi2c1, HM3301_ADDR, d, 29, 200) != HAL_OK)
    return HAL_ERROR;

  uint8_t sum = 0;
  for (int i = 0; i < 28; i++) sum += d[i];
  if (sum != d[28]) return HAL_ERROR;

  pm1_0 = (uint16_t)((d[10] << 8) | d[11]);
  pm2_5 = (uint16_t)((d[12] << 8) | d[13]);
  pm10  = (uint16_t)((d[14] << 8) | d[15]);
  aqi_value = pm25_to_aqi((float)pm2_5);
  return HAL_OK;
}

//---------------------------Magnetometer (LIS3MDL)---------------------------//

static void lis3mdl_init(void)
{
  uint8_t cfg[4] = {0x70, 0x00, 0x00, 0x0C};
  if (HAL_I2C_Mem_Write(&hi2c2, LIS3MDL_ADDR, 0x20 | 0x80, I2C_MEMADD_SIZE_8BIT, cfg, 4, 100) != HAL_OK)
    printf("LIS3MDL init failed\r\n");
}

static int lis3mdl_read_ut(void)
{
  uint8_t d[6];
  if (HAL_I2C_Mem_Read(&hi2c2, LIS3MDL_ADDR, 0x28 | 0x80, I2C_MEMADD_SIZE_8BIT, d, 6, 100) != HAL_OK)
    return -1;
  float x = (int16_t)((d[1] << 8) | d[0]) / 68.42f;
  float y = (int16_t)((d[3] << 8) | d[2]) / 68.42f;
  float z = (int16_t)((d[5] << 8) | d[4]) / 68.42f;
  return (int)sqrtf(x * x + y * y + z * z);
}

//--------------------------------SHARP Display & Font---------------------------------//

static const uint8_t font5x7[128][5] = {
  [' '] = {0x00, 0x00, 0x00, 0x00, 0x00},
  ['.'] = {0x00, 0x60, 0x60, 0x00, 0x00},
  [':'] = {0x00, 0x36, 0x36, 0x00, 0x00},
  ['-'] = {0x08, 0x08, 0x08, 0x08, 0x08},
  ['/'] = {0x20, 0x10, 0x08, 0x04, 0x02},
  ['%'] = {0x23, 0x13, 0x08, 0x64, 0x62},
  ['0'] = {0x3E, 0x51, 0x49, 0x45, 0x3E},
  ['1'] = {0x00, 0x42, 0x7F, 0x40, 0x00},
  ['2'] = {0x42, 0x61, 0x51, 0x49, 0x46},
  ['3'] = {0x21, 0x41, 0x45, 0x4B, 0x31},
  ['4'] = {0x18, 0x14, 0x12, 0x7F, 0x10},
  ['5'] = {0x27, 0x45, 0x45, 0x45, 0x39},
  ['6'] = {0x3C, 0x4A, 0x49, 0x49, 0x30},
  ['7'] = {0x01, 0x71, 0x09, 0x05, 0x03},
  ['8'] = {0x36, 0x49, 0x49, 0x49, 0x36},
  ['9'] = {0x06, 0x49, 0x49, 0x29, 0x1E},
  ['A'] = {0x7E, 0x11, 0x11, 0x11, 0x7E},
  ['B'] = {0x7F, 0x49, 0x49, 0x49, 0x36},
  ['C'] = {0x3E, 0x41, 0x41, 0x41, 0x22},
  ['D'] = {0x7F, 0x41, 0x41, 0x22, 0x1C},
  ['E'] = {0x7F, 0x49, 0x49, 0x49, 0x41},
  ['F'] = {0x7F, 0x09, 0x09, 0x09, 0x01},
  ['G'] = {0x3E, 0x41, 0x49, 0x49, 0x7A},
  ['H'] = {0x7F, 0x08, 0x08, 0x08, 0x7F},
  ['I'] = {0x00, 0x41, 0x7F, 0x41, 0x00},
  ['L'] = {0x7F, 0x40, 0x40, 0x40, 0x40},
  ['M'] = {0x7F, 0x02, 0x0C, 0x02, 0x7F},
  ['N'] = {0x7F, 0x04, 0x08, 0x10, 0x7F},
  ['O'] = {0x3E, 0x41, 0x41, 0x41, 0x3E},
  ['P'] = {0x7F, 0x09, 0x09, 0x09, 0x06},
  ['Q'] = {0x3E, 0x41, 0x51, 0x21, 0x5E},
  ['R'] = {0x7F, 0x09, 0x19, 0x29, 0x46},
  ['S'] = {0x46, 0x49, 0x49, 0x49, 0x31},
  ['T'] = {0x01, 0x01, 0x7F, 0x01, 0x01},
  ['U'] = {0x3F, 0x40, 0x40, 0x40, 0x3F},
  ['W'] = {0x3F, 0x40, 0x38, 0x40, 0x3F},
  ['Y'] = {0x07, 0x08, 0x70, 0x08, 0x07},
  ['a'] = {0x20, 0x54, 0x54, 0x54, 0x78},
  ['b'] = {0x7F, 0x48, 0x44, 0x44, 0x38},
  ['d'] = {0x38, 0x44, 0x44, 0x48, 0x7F},
  ['e'] = {0x38, 0x54, 0x54, 0x54, 0x18},
  ['g'] = {0x18, 0xA4, 0xA4, 0xA4, 0x7C},
  ['h'] = {0x7F, 0x08, 0x04, 0x04, 0x78},
  ['i'] = {0x00, 0x44, 0x7D, 0x40, 0x00},
  ['m'] = {0x7C, 0x04, 0x18, 0x04, 0x78},
  ['n'] = {0x7C, 0x08, 0x04, 0x04, 0x78},
  ['o'] = {0x38, 0x44, 0x44, 0x44, 0x38},
  ['p'] = {0xFC, 0x24, 0x24, 0x24, 0x18},
  ['r'] = {0x7C, 0x08, 0x04, 0x04, 0x08},
  ['s'] = {0x48, 0x54, 0x54, 0x54, 0x20},
  ['t'] = {0x04, 0x3F, 0x44, 0x40, 0x20},
  ['u'] = {0x3C, 0x40, 0x40, 0x20, 0x7C},
};

void sharp_clear_buffer(void)
{
    memset(fb, 0xFF, sizeof(fb));
}

void sharp_set_pixel(int x, int y, int black)
{
    if (x < 0 || x >= SHARP_W || y < 0 || y >= SHARP_H) return;
    if (black) fb[y][x >> 3] &= ~(1 << (x & 7));
    else       fb[y][x >> 3] |=  (1 << (x & 7));
}

static void sharp_draw_char(int x, int y, char c, int scale)
{
    uint8_t idx = (uint8_t)c;
    if (idx >= 128) idx = ' ';
    const uint8_t *glyph = font5x7[idx];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (1u << row)) {
                for (int dy = 0; dy < scale; dy++) {
                    for (int dx = 0; dx < scale; dx++) {
                        sharp_set_pixel(x + col * scale + dx, y + row * scale + dy, 1);
                    }
                }
            }
        }
    }
}

static void sharp_draw_text(int x, int y, const char *str, int scale)
{
    int cursor_x = x;
    while (*str) {
        sharp_draw_char(cursor_x, y, *str, scale);
        cursor_x += 6 * scale;
        str++;
    }
}

void sharp_refresh(void)
{
    uint8_t cmd  = 0x01 | vcom;
    uint8_t zero = 0x00;
    vcom ^= 0x02;

    HAL_GPIO_WritePin(SHARP_CS_GPIO_Port, SHARP_CS_Pin, GPIO_PIN_SET);
    HAL_SPI_Transmit(&hspi1, &cmd, 1, 100);
    for (uint16_t line = 1; line <= SHARP_H; line++) {
        uint8_t addr = (uint8_t)line;
        HAL_SPI_Transmit(&hspi1, &addr, 1, 100);
        HAL_SPI_Transmit(&hspi1, fb[line - 1], SHARP_BPL, 100);
        HAL_SPI_Transmit(&hspi1, &zero, 1, 100);
    }
    HAL_SPI_Transmit(&hspi1, &zero, 1, 100);
    HAL_GPIO_WritePin(SHARP_CS_GPIO_Port, SHARP_CS_Pin, GPIO_PIN_RESET);
}


//---------------------NEOPIXEL--------------------------------//


static void neopixel_dwt_init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  DWT->CYCCNT = 0;
}

__attribute__((optimize("O2")))
static void neopixel_send_byte(uint8_t byte)
{
  for (uint8_t mask = 0x80; mask; mask >>= 1) {
    uint32_t high = (byte & mask) ? 34 : 12;
    uint32_t start = DWT->CYCCNT;
    LED_DIN_PORT->BSRR = LED_DIN_Pin;
    while (DWT->CYCCNT - start < high) {}
    LED_DIN_PORT->BRR = LED_DIN_Pin;
    while (DWT->CYCCNT - start < 60) {}
  }
}

static uint8_t led_red[NEOPIXEL_COUNT];
static uint8_t led_green[NEOPIXEL_COUNT];
static uint8_t led_blue[NEOPIXEL_COUNT];

static void led_set(int i, int found, int good)
{
  if (!found)    { led_red[i] = 8; led_green[i] = 2; }
  else if (good) { led_red[i] = 0; led_green[i] = 4; }
  else           { led_red[i] = 4; led_green[i] = 0; }
  led_blue[i] = 0;
}

static void neopixel_show(void)
{
  __disable_irq();
  __HAL_FLASH_SET_LATENCY(FLASH_LATENCY_2);
  while (__HAL_FLASH_GET_LATENCY() != FLASH_LATENCY_2) {}
  __HAL_RCC_MSI_RANGE_CONFIG(RCC_MSIRANGE_11);
  while (!__HAL_RCC_GET_FLAG(RCC_FLAG_MSIRDY)) {}

  for (int i = 0; i < NEOPIXEL_COUNT; i++) {
    neopixel_send_byte(led_green[i]);
    neopixel_send_byte(led_red[i]);
    neopixel_send_byte(led_blue[i]);
    neopixel_send_byte(0);
  }

  __HAL_RCC_MSI_RANGE_CONFIG(RCC_MSIRANGE_6);
  while (!__HAL_RCC_GET_FLAG(RCC_FLAG_MSIRDY)) {}
  __HAL_FLASH_SET_LATENCY(FLASH_LATENCY_0);
  __enable_irq();

  HAL_Delay(1);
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
  MX_ADC1_Init();
  MX_I2C1_Init();
  MX_I2C2_Init();
  MX_SPI1_Init();
  MX_TIM6_Init();
  MX_USART1_UART_Init();
  MX_DFSDM1_Init();
  MX_BlueNRG_MS_Init();
  /* USER CODE BEGIN 2 */

  //-----------------------------------I2C Setup---------------------------------------//
  HAL_Delay(500);
  test_status = HAL_I2C_IsDeviceReady(&hi2c2, (0x5D << 1), 3, 100);

  //-------------------------I2C1 Scan (External/Grove)--------------------------------//

  printf("Scanning I2C1 (External/Grove)...\r\n");
  for (uint16_t i = 1; i < 128; i++) {
      if (HAL_I2C_IsDeviceReady(&hi2c1, (i << 1), 1, 10) == HAL_OK) {
          printf("Found device on I2C1 at address: 0x%02X\r\n", i);
      }
  }

  //-------------------------I2C2 Scan (Internal)-------------------------------------//

  printf("Scanning I2C2 (Internal)...\r\n");
  for (uint16_t i = 1; i < 128; i++) {
      if (HAL_I2C_IsDeviceReady(&hi2c2, (i << 1), 1, 10) == HAL_OK) {
          printf("Found device on I2C2 at address: 0x%02X\r\n", i);
      }
  }

  //---------------------------Luftdruck Sensor (LPS22HB)-----------------------------//
  HAL_Delay(100);

  uint8_t who = 0;
  HAL_StatusTypeDef st = HAL_I2C_Mem_Read(&hi2c2, LPS22HB_ADDR, 0x0F,
                                          I2C_MEMADD_SIZE_8BIT, &who, 1, 100);
  printf("WHO_AM_I: status=%d, value=0x%02X (LPS22HB = 0xB1)\r\n", st, who);

  uint8_t ctrl = 0x32;
  HAL_I2C_Mem_Write(&hi2c2, LPS22HB_ADDR, 0x10, I2C_MEMADD_SIZE_8BIT, &ctrl, 1, 100);

  //-------------------------Temperatur & Feuchte (HTS221)----------------------------//

  hts_ok = (hts221_init() == HAL_OK);
  if (!hts_ok) printf("HTS221 init failed\r\n");

  //-------------------------------------Mikrofon-------------------------------------//

  if (HAL_DFSDM_FilterRegularStart(&hdfsdm1_filter0) != HAL_OK)
      printf("Microphone start failed\r\n");

  //------------------------------Air-Quality (HM3301)--------------------------------//

  hm_ok = (hm3301_init() == HAL_OK);
  if (!hm_ok) printf("HM3301 init failed\r\n");

  //------------------------------Magnetometer (LIS3MDL)------------------------------//

  lis3mdl_init();

  sharp_clear_buffer();

  neopixel_dwt_init();


  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    MX_BlueNRG_MS_Process();
    /* USER CODE BEGIN 3 */

    if (cmd_ready) { handle_command(cmd_line); cmd_ready = 0; }


    if (HAL_GetTick() - last_tick >= 1000)
    {
      last_tick = HAL_GetTick();

      int lps_found = 0, hts_found = 0, hm_found = 0;
      //-------------------------pressure sensor (LPS22HB)--------------------------//
      uint8_t buf[5];
      if (HAL_I2C_Mem_Read(&hi2c2, LPS22HB_ADDR, 0x28, I2C_MEMADD_SIZE_8BIT, buf, 5, 100) == HAL_OK)
      {
        int32_t raw_p = (int32_t)(((uint32_t)buf[2] << 16) | ((uint32_t)buf[1] << 8) | buf[0]);
        int16_t raw_t = (int16_t)(((uint16_t)buf[4] << 8) | buf[3]);

        int32_t p_x100 = (int32_t)(((int64_t)raw_p * 100) / 4096);
        int32_t t_x100 = raw_t;

        pressure_hpa  = raw_p / 4096.0f;
        temperature_c = raw_t / 100.0f;

        lps_found = 1;

        printf("P = %ld.%02ld hPa, T = %ld.%02ld C\r\n",
               (long)(p_x100 / 100), (long)(p_x100 % 100),
               (long)(t_x100 / 100), (long)labs(t_x100 % 100));
      }
      else
      {
        printf("I2C read failed\r\n");
      }

      //-------------------------Temperature & Humidity(HTS221)--------------------------//

      if (hts_ok && hts221_read() == HAL_OK)
      {
        int t = (int)(temp_hts_c * 100.0f);
        int h = (int)(humidity_rh * 100.0f);
        printf("HTS221: T = %d.%02d C, RH = %d.%02d %%\r\n",
               t / 100, abs(t % 100), h / 100, h % 100);
        hts_found = 1;
      }
      else if (hts_ok)
      {
        printf("HTS221 read failed\r\n");
      }

      //-------------------------Microphone--------------------------//

      sound_db = mic_measure_db();
      printf("Sound: %d dB (approx.)\r\n", (int)sound_db);

      //-------------------------Air-Quality (HM3301)--------------------------//
      if (hm_ok && hm3301_read() == HAL_OK)
      {
        printf("PM1.0 = %u, PM2.5 = %u, PM10 = %u ug/m3, AQI = %d\r\n",
               (unsigned)pm1_0, (unsigned)pm2_5, (unsigned)pm10, aqi_value);
        hm_found = 1;
      }
      else if (hm_ok)
      {
        printf("HM3301 read failed\r\n");
      }

      int mag_ut = lis3mdl_read_ut();
      printf("Mag: %d uT\r\n", mag_ut);

      //-------------------------Bluetooth telemetry--------------------------//

      printf("BLE connected = %d\r\n", (int)connected);
      if (connected) {
         send_telemetry(to_x10(temp_hts_c), to_x10(humidity_rh), to_x10(pressure_hpa), aqi_value, mag_ut, (int)sound_db);
      }

      if (cmd_ready) { handle_command(cmd_line); cmd_ready = 0; }


      //-------------------------LED-ALERT-------------------------------------------------------//

      int alert = (temp_hts_c > thr.temp) || (humidity_rh > thr.humidity) ||
                        (pressure_hpa > thr.pressure) || (aqi_value > thr.aqi) ||
                        ((int)sound_db > thr.sound) || (mag_ut > thr.mag);
            printf("ALERT = %d\r\n", alert);

      led_set(0, hts_found, temp_hts_c   <= thr.temp);
      led_set(1, hts_found, humidity_rh  <= thr.humidity);
      led_set(2, lps_found, pressure_hpa <= thr.pressure);
      led_set(3, hm_found,  aqi_value    <= thr.aqi);
      led_set(4, sound_db >= 0.0f, (int)sound_db <= thr.sound);
      led_set(5, mag_ut >= 0,      mag_ut <= thr.mag);
      led_set(7, 1, connected);
      neopixel_show();


      //-------------------------Display--------------------------//

      char line[48];
      sharp_clear_buffer();

      int t10 = to_x10(temp_hts_c);
      int h10 = to_x10(humidity_rh);
      int p10 = to_x10(pressure_hpa);
      int s_db = (int)sound_db;

      sharp_draw_text(16, 12, "EM SYSTEM MONITOR", 3);

      snprintf(line, sizeof(line), "TEMP: %s%d.%d C",
               t10 < 0 ? "-" : "", abs(t10) / 10, abs(t10) % 10);
      sharp_draw_text(16, 52, line, 2);

      snprintf(line, sizeof(line), "HUM : %s%d.%d %%",
               h10 < 0 ? "-" : "", abs(h10) / 10, abs(h10) % 10);
      sharp_draw_text(16, 80, line, 2);

      snprintf(line, sizeof(line), "PRES: %s%d.%d hPa",
               p10 < 0 ? "-" : "", abs(p10) / 10, abs(p10) % 10);
      sharp_draw_text(16, 108, line, 2);

      snprintf(line, sizeof(line), "PM2.5: %u  AQI: %d", (unsigned)pm2_5, aqi_value);
      sharp_draw_text(16, 136, line, 2);

      snprintf(line, sizeof(line), "SOUND: %d dB", s_db);
      sharp_draw_text(16, 164, line, 2);

      snprintf(line, sizeof(line), "MAGNET : %d uT", mag_ut);
      sharp_draw_text(16, 188, line, 2);

      snprintf(line, sizeof(line), "ALERT: %s  BLE: %s",
               alert ? "YES" : "NO", connected ? "ON" : "OFF");
      sharp_draw_text(16, 216, line, 2);

      sharp_refresh();

    }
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
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = 0;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_6;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_MSI;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_MultiModeTypeDef multimode = {0};
  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  hadc1.Init.DMAContinuousRequests = DISABLE;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc1.Init.OversamplingMode = DISABLE;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the ADC multi-mode
  */
  multimode.Mode = ADC_MODE_INDEPENDENT;
  if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multimode) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_1;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_2CYCLES_5;
  sConfig.SingleDiff = ADC_SINGLE_ENDED;
  sConfig.OffsetNumber = ADC_OFFSET_NONE;
  sConfig.Offset = 0;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief DFSDM1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_DFSDM1_Init(void)
{

  /* USER CODE BEGIN DFSDM1_Init 0 */

  /* USER CODE END DFSDM1_Init 0 */

  /* USER CODE BEGIN DFSDM1_Init 1 */

  /* USER CODE END DFSDM1_Init 1 */
  hdfsdm1_filter0.Instance = DFSDM1_Filter0;
  hdfsdm1_filter0.Init.RegularParam.Trigger = DFSDM_FILTER_SW_TRIGGER;
  hdfsdm1_filter0.Init.RegularParam.FastMode = DISABLE;
  hdfsdm1_filter0.Init.RegularParam.DmaMode = DISABLE;
  hdfsdm1_filter0.Init.FilterParam.SincOrder = DFSDM_FILTER_SINC3_ORDER;
  hdfsdm1_filter0.Init.FilterParam.Oversampling = 256;
  hdfsdm1_filter0.Init.FilterParam.IntOversampling = 1;
  if (HAL_DFSDM_FilterInit(&hdfsdm1_filter0) != HAL_OK)
  {
    Error_Handler();
  }
  hdfsdm1_channel2.Instance = DFSDM1_Channel2;
  hdfsdm1_channel2.Init.OutputClock.Activation = ENABLE;
  hdfsdm1_channel2.Init.OutputClock.Selection = DFSDM_CHANNEL_OUTPUT_CLOCK_SYSTEM;
  hdfsdm1_channel2.Init.OutputClock.Divider = 2;
  hdfsdm1_channel2.Init.Input.Multiplexer = DFSDM_CHANNEL_EXTERNAL_INPUTS;
  hdfsdm1_channel2.Init.Input.DataPacking = DFSDM_CHANNEL_STANDARD_MODE;
  hdfsdm1_channel2.Init.Input.Pins = DFSDM_CHANNEL_SAME_CHANNEL_PINS;
  hdfsdm1_channel2.Init.SerialInterface.Type = DFSDM_CHANNEL_SPI_RISING;
  hdfsdm1_channel2.Init.SerialInterface.SpiClock = DFSDM_CHANNEL_SPI_CLOCK_INTERNAL;
  hdfsdm1_channel2.Init.Awd.FilterOrder = DFSDM_CHANNEL_FASTSINC_ORDER;
  hdfsdm1_channel2.Init.Awd.Oversampling = 1;
  hdfsdm1_channel2.Init.Offset = 0;
  hdfsdm1_channel2.Init.RightBitShift = 9;
  if (HAL_DFSDM_ChannelInit(&hdfsdm1_channel2) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_DFSDM_FilterConfigRegChannel(&hdfsdm1_filter0, DFSDM_CHANNEL_2, DFSDM_CONTINUOUS_CONV_ON) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN DFSDM1_Init 2 */

  /* USER CODE END DFSDM1_Init 2 */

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
  hi2c1.Init.Timing = 0x00100D14;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief I2C2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C2_Init(void)
{

  /* USER CODE BEGIN I2C2_Init 0 */

  /* USER CODE END I2C2_Init 0 */

  /* USER CODE BEGIN I2C2_Init 1 */

  /* USER CODE END I2C2_Init 1 */
  hi2c2.Instance = I2C2;
  hi2c2.Init.Timing = 0x00100D14;
  hi2c2.Init.OwnAddress1 = 0;
  hi2c2.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c2.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c2.Init.OwnAddress2 = 0;
  hi2c2.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
  hi2c2.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c2.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c2) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c2, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c2, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C2_Init 2 */

  /* USER CODE END I2C2_Init 2 */

}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_LSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7;
  hspi1.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi1.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief TIM6 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM6_Init(void)
{

  /* USER CODE BEGIN TIM6_Init 0 */

  /* USER CODE END TIM6_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM6_Init 1 */

  /* USER CODE END TIM6_Init 1 */
  htim6.Instance = TIM6;
  htim6.Init.Prescaler = 0;
  htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim6.Init.Period = 65535;
  htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim6, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM6_Init 2 */

  /* USER CODE END TIM6_Init 2 */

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
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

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
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, SHARP_CS_Pin|LED_DIN_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_13, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_SET);

  /*Configure GPIO pin : PE6 */
  GPIO_InitStruct.Pin = GPIO_PIN_6;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOE, &GPIO_InitStruct);

  /*Configure GPIO pins : SHARP_CS_Pin PA8 LED_DIN_Pin */
  GPIO_InitStruct.Pin = SHARP_CS_Pin|GPIO_PIN_8|LED_DIN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : PD13 */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
int _write(int file, char *ptr, int len)
{
  HAL_UART_Transmit(&huart1, (uint8_t *)ptr, len, HAL_MAX_DELAY);
  return len;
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
