# rd91_hub033 - N32WB033 Hub 固件（GCC，无 Keil）
#
# BOARD=hub（默认）：真实 Hub 板 IMB-WB033-CAR01-V1
#   BLE + 片间 USART2 + 电源使能 + 报警灯 + G452 BOOT0/NRST
# BOARD=stb：N32WB033CEQ7_STB 评估板 bring-up（雷达/语音/段码屏/IMU/充电）
#
# 编译： make -j8                    # Hub 板
#        make BOARD=stb -j8          # 评估板旧固件
# 发布： make release=y -j8
# 清理： make clean

TARGET    = rd91_hub033
BUILD_DIR = build

# hub = 真实 Hub 板；stb = 评估板
BOARD ?= hub
# 台架验证 CW2217（评估板 I2C1 PA1/PA0）时置 1；真实 Hub 板保持 0
RD91_GAUGE_BENCH_WB033 ?= 0
# APR 调试旁路：广播 state=0x02、cmd2/cmd3 接受调试码、不强制 cmd3
RD91_APR_DEBUG ?= 1

# Windows（PowerShell / Git Bash）没有 Unix 的 rm/mkdir，用 cmd 内置命令；
# Linux/WSL/CI 用 rm/mkdir。
ifeq ($(OS),Windows_NT)
MKDIR = powershell -NoProfile -Command "New-Item -ItemType Directory -Force '$(BUILD_DIR)' | Out-Null"
CLEAN = powershell -NoProfile -Command "Remove-Item -Recurse -Force '$(BUILD_DIR)' -ErrorAction SilentlyContinue; exit 0"
else
MKDIR = mkdir -p $(BUILD_DIR)
CLEAN = rm -rf $(BUILD_DIR)
endif

SDK_ROOT ?= D:/Tangshi/Project/N32Demo/_sdk/NSING.N32WB033_Library.1.0.1

ifeq ($(release), y)
OPT = -Os
else
OPT = -O1
endif

PREFIX = arm-none-eabi-
CC = $(PREFIX)gcc
CP = $(PREFIX)objcopy
SZ = $(PREFIX)size

CPU = -mcpu=cortex-m0plus -mthumb
MCU = $(CPU) -mfloat-abi=soft

DEFS  = -DN32WB033
DEFS += -DUSE_STDPERIPH_DRIVER
DEFS += -DUSE_BLE_ROM_API
DEFS += -DRD91_GAUGE_BENCH_WB033=$(RD91_GAUGE_BENCH_WB033)
DEFS += -DRD91_APR_DEBUG=$(RD91_APR_DEBUG)

FW  = $(SDK_ROOT)/firmware
BSP = $(SDK_ROOT)/projects/n32wb033_EVAL/bsp
BLE_LIB = $(SDK_ROOT)/middlewares/Nationstech/ble_library

ifeq ($(BOARD),stb)
C_SOURCES  = src/main.c
C_SOURCES += src/app/alarm.c
C_SOURCES += src/services/console.c
C_SOURCES += src/drivers/board.c
C_SOURCES += src/drivers/radar.c
C_SOURCES += src/drivers/voice.c
C_SOURCES += src/drivers/seg_lcd.c
C_SOURCES += src/drivers/imu.c
C_SOURCES += src/app/imu_app.c
C_SOURCES += src/drivers/charger.c
DEFS += -DRD91_BOARD_STB
# 台架外挂模块：1 = STB 评估板 + SGM41512/IMU 模块；真实板/拆掉模块时设 0
RD91_BENCH_MODULES ?= 1
else
C_SOURCES  = src/main_hub.c
C_SOURCES += src/drivers/board_hub.c
C_SOURCES += src/drivers/hub_link.c
C_SOURCES += src/drivers/cw2217.c
C_SOURCES += src/services/console_hub.c
DEFS += -DRD91_BOARD_HUB
# 真实 Hub 板：充电/IMU 在 G452 侧，WB033 不实例化
RD91_BENCH_MODULES ?= 0
endif
DEFS += -DRD91_BENCH_MODULES=$(RD91_BENCH_MODULES)
# 台架 IMU 运行时是否轮询充电器（排查共享 I2C 冲突时可设 0）
RD91_CHG_POLL_EN ?= 1
DEFS += -DRD91_CHG_POLL_EN=$(RD91_CHG_POLL_EN)
# 台架 IMU I2C 速率：按要求统一 400k
RD91_IMU_I2C_SPEED ?= 400000
DEFS += -DRD91_IMU_I2C_SPEED=$(RD91_IMU_I2C_SPEED)
# I2C1 是 IMU/充电器/CW2217 共享的，统一用同一个速率
DEFS += -DRD91_I2C1_SPEED=$(RD91_IMU_I2C_SPEED)
# IMU 采样参数（都可命令行覆盖，不用改文件）：
#   FS:   0=±2g 1=±4g 2=±8g 3=±16g
#   ODR:  3=1000Hz 4=500 5=250 6=125 7=62.5 8=31.25
#   ANYM: Any-Motion 阈值，单位 1/32g（2 = 0.0625g）
RD91_IMU_ACCEL_FS_CODE  ?= 2
RD91_IMU_ACCEL_ODR_CODE ?= 5
RD91_IMU_ANYM_THR_LSB   ?= 4
RD91_IMU_GYRO_EN        ?= 1
DEFS += -DRD91_IMU_ACCEL_FS_CODE=$(RD91_IMU_ACCEL_FS_CODE)
DEFS += -DRD91_IMU_ACCEL_ODR_CODE=$(RD91_IMU_ACCEL_ODR_CODE)
DEFS += -DRD91_IMU_ANYM_THR_LSB=$(RD91_IMU_ANYM_THR_LSB)
DEFS += -DRD91_IMU_GYRO_EN=$(RD91_IMU_GYRO_EN)
# 冲击检测阈值（mg / ms），换壳或换安装方式后重新标定
RD91_IMPACT_ENTER_MG   ?= 2000
RD91_IMPACT_RELEASE_MG ?= 1500
RD91_IMPACT_GAP_MS     ?= 150
DEFS += -DRD91_IMPACT_ENTER_MG=$(RD91_IMPACT_ENTER_MG)
DEFS += -DRD91_IMPACT_RELEASE_MG=$(RD91_IMPACT_RELEASE_MG)
DEFS += -DRD91_IMPACT_GAP_MS=$(RD91_IMPACT_GAP_MS)
# 入侵判定：布防未鉴权时，10 秒内 3 次冲击
RD91_INTRUSION_COUNT     ?= 3
RD91_INTRUSION_WINDOW_MS ?= 10000
DEFS += -DRD91_INTRUSION_COUNT=$(RD91_INTRUSION_COUNT)
DEFS += -DRD91_INTRUSION_WINDOW_MS=$(RD91_INTRUSION_WINDOW_MS)
# 车辆位移判据：500ms 窗口，窗口合位移 > ENTER_MM 判移动
RD91_VEH_ENTER_MM ?= 250
RD91_VEH_EXIT_MM  ?= 150
DEFS += -DRD91_VEH_ENTER_MM=$(RD91_VEH_ENTER_MM)
DEFS += -DRD91_VEH_EXIT_MM=$(RD91_VEH_EXIT_MM)

C_SOURCES += src/services/tick.c
C_SOURCES += src/services/logctl.c
C_SOURCES += src/app/hub_business.c
C_SOURCES += src/services/retarget.c
C_SOURCES += src/proto/proto_codec.c
C_SOURCES += src/proto/apr_proto.c
C_SOURCES += src/dp/dp_codec.c
C_SOURCES += src/dp/rd91_dp.c
C_SOURCES += src/ble/ble_app.c
C_SOURCES += src/ble/hub/hub_app.c
C_SOURCES += src/ble/fob/fob_central.c
C_SOURCES += $(BSP)/src/log.c
# 注意：不编译 bsp/src/delay.c —— 它把 SysTick 当一次性延时用（关中断），
# 与 src/tick.c 的 1ms 节拍冲突。延时统一用 tick_delay_ms()/delay_us()。
C_SOURCES += $(FW)/CMSIS/device/system_n32wb033.c
C_SOURCES += $(FW)/n32wb033_std_periph_driver/src/misc.c
C_SOURCES += $(FW)/n32wb033_std_periph_driver/src/n32wb033_exti.c
C_SOURCES += $(FW)/n32wb033_std_periph_driver/src/n32wb033_gpio.c
C_SOURCES += $(FW)/n32wb033_std_periph_driver/src/n32wb033_rcc.c
C_SOURCES += $(FW)/n32wb033_std_periph_driver/src/n32wb033_usart.c
C_SOURCES += $(FW)/n32wb033_std_periph_driver/src/n32wb033_i2c.c

# BLE 协议栈（ROM API）——M1：先接进来编译，初始化和服务在 src/ble/ 里逐步加
C_SOURCES += $(BLE_LIB)/ns_ble_stack/stack_common/rwip_driver.c
C_SOURCES += $(BLE_LIB)/ns_ble_stack/ip/ble/hl/src/att/lib_att.c
C_SOURCES += $(BLE_LIB)/ns_ble_profile/prf.c
C_SOURCES += $(BLE_LIB)/ns_ble_profile/prf_utils.c
C_SOURCES += $(BLE_LIB)/ns_ble_profile/prf_utils_128.c
C_SOURCES += $(BLE_LIB)/ns_library/sec/ns_sec.c
C_SOURCES += $(BLE_LIB)/ns_library/sleep/ns_sleep.c
C_SOURCES += $(BLE_LIB)/ns_library/timer/ns_timer.c
C_SOURCES += $(BLE_LIB)/ns_library/ble/ns_ble.c
C_SOURCES += $(BLE_LIB)/ns_library/ble/ns_ble_task.c

# 16-bit raw data transfer server（APR 0xFFF0/F1/F2）；
# 客户端自己用 GATTC 实现（两路），不编译 SDK 的单实例 RDTSC 客户端
C_SOURCES += $(BLE_LIB)/ns_ble_profile/rdts/rdtss/src/rdtss_16bit.c
C_SOURCES += $(BLE_LIB)/ns_ble_profile/rdts/rdtss/src/rdtss_16bit_task.c
C_SOURCES += $(BLE_LIB)/ns_ble_profile/rdts/rdts_common.c

ASM_SOURCES = $(FW)/CMSIS/device/startup/startup_n32wb033_gcc.s
ASM_SOURCES += src/ble/rom_symbols.s

C_INCLUDES  = -Isrc
C_INCLUDES += -Isrc/app
C_INCLUDES += -Isrc/services
C_INCLUDES += -Isrc/drivers
C_INCLUDES += -Isrc/proto
C_INCLUDES += -Isrc/dp
C_INCLUDES += -I$(BSP)/inc
C_INCLUDES += -I$(FW)/CMSIS/core
C_INCLUDES += -I$(FW)/CMSIS/device
C_INCLUDES += -I$(FW)/n32wb033_std_periph_driver/inc
C_INCLUDES += -Isrc/ble
C_INCLUDES += -Isrc/ble/hub
C_INCLUDES += -Isrc/ble/fob
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/dis/diss/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/bas/bass/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/hogp
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/hogp/hogpd/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/hogp/hogpd/src
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/hrp
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/hrp/hrps/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/hrp/hrps/src
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/rdts
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/rdts/rdtss/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_profile/rdts/rdtsc/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ahi/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/hl/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/hl/inc
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/hl/src/gap
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/hl/src/gatt
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/hl/src/l2c
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/ll/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/ll/src
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/ll/src/llc
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/ll/src/lld
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/ble/ll/src/llm
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/em/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/hci/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/ip/sch/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/aes/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/common/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/common/src
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/dbg/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/ecc_p256/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/h4tl/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/ke/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/modules/rwip/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/rfinit/api
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/arch
C_INCLUDES += -I$(BLE_LIB)/ns_ble_stack/stack_common
C_INCLUDES += -I$(BLE_LIB)/ns_library/adv
C_INCLUDES += -I$(BLE_LIB)/ns_library/timer
C_INCLUDES += -I$(BLE_LIB)/ns_library/log
C_INCLUDES += -I$(BLE_LIB)/ns_library/delay
C_INCLUDES += -I$(BLE_LIB)/ns_library/sleep
C_INCLUDES += -I$(BLE_LIB)/ns_library/sec
C_INCLUDES += -I$(BLE_LIB)/ns_library/ble
C_INCLUDES += -I$(BLE_LIB)/ns_library/dfu

CFLAGS  = $(MCU) $(DEFS) $(C_INCLUDES) $(OPT) -Wall -fdata-sections -ffunction-sections -g -gdwarf-2
ASFLAGS = $(MCU) $(OPT) -Wall -fdata-sections -ffunction-sections -g -gdwarf-2

LDSCRIPT = n32wb033_flash.ld
LDFLAGS  = $(MCU) -specs=nano.specs -specs=nosys.specs -T$(LDSCRIPT) \
           -Wl,-Map=$(BUILD_DIR)/$(TARGET).map,--cref -Wl,--gc-sections -lm

OBJECTS  = $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
vpath %.c $(sort $(dir $(C_SOURCES)))
OBJECTS += $(addprefix $(BUILD_DIR)/,$(notdir $(ASM_SOURCES:.s=.o)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

$(BUILD_DIR)/%.o: %.c Makefile | $(BUILD_DIR)
	$(CC) -c $(CFLAGS) -MMD -MP -MF"$(@:%.o=%.d)" $< -o $@

$(BUILD_DIR)/%.o: %.s Makefile | $(BUILD_DIR)
	$(CC) -c $(ASFLAGS) $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) Makefile $(LDSCRIPT)
	$(CC) $(OBJECTS) $(LDFLAGS) -o $@
	$(SZ) $@

$(BUILD_DIR)/%.hex: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(CP) -O ihex -S $< $@

$(BUILD_DIR)/%.bin: $(BUILD_DIR)/%.elf | $(BUILD_DIR)
	$(CP) -O binary -S $< $@

$(BUILD_DIR):
	$(MKDIR)

clean:
	-$(CLEAN)

-include $(wildcard $(BUILD_DIR)/*.d)

.PHONY: all clean
