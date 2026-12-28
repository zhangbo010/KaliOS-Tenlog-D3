/**
 * Tenlog MB1 V3.0 / v3.1.1 (HC32F460PETB, 100-pin, 512KB Flash, 0x8000 offset)
 * Verified from tenlog/TL-D3V2 pins_TL_V101.h and live M503 snapshot.
 */
#pragma once

#include "env_validate.h"

#ifndef BOARD_INFO_NAME
  #define BOARD_INFO_NAME      "TENLOG MB1 V3.0"
#endif
#ifndef DEFAULT_MACHINE_NAME
  #define DEFAULT_MACHINE_NAME "TENLOG D3 IDEX"
#endif

#define BOARD_NO_NATIVE_USB

#ifndef BOARD_XTAL_FREQUENCY
  #define BOARD_XTAL_FREQUENCY          8000000  // 8 MHz XTAL
#endif

//
// EEPROM (24C16 on I2C PA12/PA11)
//
#if NO_EEPROM_SELECTED
  #define IIC_BL24CXX_EEPROM
  #undef NO_EEPROM_SELECTED
#endif
#if ENABLED(IIC_BL24CXX_EEPROM)
  #define IIC_EEPROM_SDA                    PA12
  #define IIC_EEPROM_SCL                    PA11
  #define MARLIN_EEPROM_SIZE              0x0800U // 2KB (24C16)
#elif ENABLED(SDCARD_EEPROM_EMULATION)
  #define MARLIN_EEPROM_SIZE              0x1000U
#endif

//
// Limit Switches
//
#define ONBOARD_ENDSTOPPULLUPS

#define X_MIN_PIN                           PC13  // X1 left carriage
#define X_MAX_PIN                           PH2   // X2 right carriage (IDEX)
#define Y_MIN_PIN                           PC3
#define Y_MAX_PIN                           -1
#define Z_MIN_PIN                           PC15  // Z1 left
#define Z_MAX_PIN                           -1
#define Z2_MIN_PIN                          PC14  // Z2 right

//
// Steppers (shared enable PB2)
//
#define X_ENABLE_PIN                        PB2
#define X_STEP_PIN                          PC7
#define X_DIR_PIN                           PC6

#define X2_ENABLE_PIN               X_ENABLE_PIN
#define X2_STEP_PIN                         PA9
#define X2_DIR_PIN                          PA8

#define Y_ENABLE_PIN                X_ENABLE_PIN
#define Y_STEP_PIN                          PB15
#define Y_DIR_PIN                           PB14

#define Z_ENABLE_PIN                X_ENABLE_PIN
#define Z_STEP_PIN                          PE13
#define Z_DIR_PIN                           PE12

#define Z2_ENABLE_PIN               X_ENABLE_PIN
#define Z2_STEP_PIN                         PB13
#define Z2_DIR_PIN                          PB12

#define E0_ENABLE_PIN               X_ENABLE_PIN
#define E0_STEP_PIN                         PB4
#define E0_DIR_PIN                          PB3

#define E1_ENABLE_PIN               X_ENABLE_PIN
#define E1_STEP_PIN                         PB6
#define E1_DIR_PIN                          PB5

//
// Temperature Sensors (NTC 100K)
//
#define TEMP_0_PIN                          PC1   // E0
#define TEMP_1_PIN                          PC2   // E1
#define TEMP_BED_PIN                        PC0   // Bed

//
// Heaters
//
#define HEATER_0_PIN                        PA5   // E0
#define HEATER_1_PIN                        PA4   // E1
#define HEATER_BED_PIN                      PE10  // Bed

//
// Fans
//
#define FAN0_PIN                            PA1   // Part cooling fan
#define FAN1_PIN                            PE8   // Hotend / secondary fan
#define FAN2_PIN                            PE3   // Chamber / controller fan

//
// Misc
//
#define FIL_RUNOUT_PIN                      PA15
#define PS_ON_PIN                           PB10
#define LED_PIN                             PE2

//
// Serial Ports
//
#define BOARD_USART2_TX_PIN                 PA2   // USB CH340 (SERIAL_PORT 2)
#define BOARD_USART2_RX_PIN                 PA3

#define BOARD_LCD_SERIAL_PORT               1
#define BOARD_USART1_TX_PIN                 PC4   // TJC4827X243_011R LCD
#define BOARD_USART1_RX_PIN                 PC5

//
// SD Card (SDIO)
//
#define ONBOARD_SDIO
#define SD_DETECT_PIN                       PE14

#define SDIO_D0_PIN                         PC8
#define SDIO_D1_PIN                         PC9
#define SDIO_D2_PIN                         PC10
#define SDIO_D3_PIN                         PC11
#define SDIO_CK_PIN                         PC12
#define SDIO_CMD_PIN                        PD2

#define BOARD_SDIO_D0                       SDIO_D0_PIN
#define BOARD_SDIO_D1                       SDIO_D1_PIN
#define BOARD_SDIO_D2                       SDIO_D2_PIN
#define BOARD_SDIO_D3                       SDIO_D3_PIN
#define BOARD_SDIO_CLK                      SDIO_CK_PIN
#define BOARD_SDIO_CMD                      SDIO_CMD_PIN
#define BOARD_SDIO_DET                      SD_DETECT_PIN

#define SCK_PIN                             -1
#define MISO_PIN                            -1
#define MOSI_PIN                            -1
#define SS_PIN                              -1
