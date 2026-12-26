//
// SantoniSensors.c
// Windows 11 ARM64 HID Sensor Minidriver (3D Accelerometer + Ambient Light Sensor)
// for Xiaomi Redmi 4X (santoni / MSM8940).
//
// Exposes two standard HID Sensor Usage Table (Page 0x20) collections to Windows'
// inbox SensorsHid.dll driver (enabling native Auto-Rotate + Auto-Brightness):
//   - Report ID 1: 3D Accelerometer (BMI160 / ICM20607 / LSM6DS3 / BMA2x2)
//   - Report ID 2: Ambient Light Sensor (STK3310 / STK3x1x / LTR559)
// Communicates directly with the sensor bus via open-drain software I2C on
// TLMM GPIO 22 (SDA) and GPIO 23 (SCL), bypassing ADSP/BLSP2 XPU restrictions.
//

#include <ntddk.h>
#include <hidport.h>

#define SANTONI_SNS_TAG             'nSnS'
#define TLMM_PHYS_BASE              0x01000000ULL
#define TLMM_PHYS_SIZE              0x00300000UL

// MSM8937/8940 Sensor I2C pins (BLSP2_QUP2)
#define GPIO_SDA                    22UL
#define GPIO_SCL                    23UL
#define TLMM_GPIO_CFG(n)            ((n) * 0x1000UL)
#define TLMM_GPIO_IN_OUT(n)         ((n) * 0x1000UL + 0x04UL)

// TLMM_GPIO_CFG bits: pull-up(0x3), func=0(GPIO), drive=4mA(1<<6), OE=BIT9
#define GPIO_CFG_INPUT_PU           0x00000043UL
#define GPIO_CFG_OUTPUT_LOW         0x00000243UL

#define REPORT_ID_ACCEL             1U
#define REPORT_ID_ALS               2U

typedef enum _ACCEL_CHIP {
    AccelNone = 0,
    AccelBmi160 = 1,
    AccelIcm20607 = 2,
    AccelLsm6ds3 = 3,
    AccelBma2x2 = 4
} ACCEL_CHIP;

typedef enum _ALS_CHIP {
    AlsNone = 0,
    AlsStk3310 = 1,
    AlsLtr559 = 2
} ALS_CHIP;

#pragma pack(push, 1)
typedef struct _HID_ACCEL_FEATURE {
    UCHAR  ReportId;        // 1
    UCHAR  ConnectionType;  // 1 = PC Integrated
    UCHAR  ReportingState;  // 2 = All Events
    UCHAR  PowerState;      // 2 = D0 Full Power
    UCHAR  SensorState;     // 2 = Ready
    ULONG  ReportInterval;  // ms (default 100)
    USHORT Sensitivity;     // 0.001 G (default 20 = 0.02 G)
} HID_ACCEL_FEATURE;

typedef struct _HID_ACCEL_INPUT {
    UCHAR  ReportId;        // 1
    UCHAR  SensorState;     // 2 = Ready
    UCHAR  SensorEvent;     // 2 = State Changed / 3 = Data Updated
    SHORT  AccelX;          // 0.001 G (1000 = 1.0 G)
    SHORT  AccelY;          // 0.001 G
    SHORT  AccelZ;          // 0.001 G
} HID_ACCEL_INPUT;

typedef struct _HID_ALS_FEATURE {
    UCHAR  ReportId;        // 2
    UCHAR  ConnectionType;  // 1 = PC Integrated
    UCHAR  ReportingState;  // 2 = All Events
    UCHAR  PowerState;      // 2 = D0 Full Power
    UCHAR  SensorState;     // 2 = Ready
    ULONG  ReportInterval;  // ms (default 500)
    USHORT Sensitivity;     // 0.01% (default 500 = 5%)
} HID_ALS_FEATURE;

typedef struct _HID_ALS_INPUT {
    UCHAR  ReportId;        // 2
    UCHAR  SensorState;     // 2 = Ready
    UCHAR  SensorEvent;     // 3 = Data Updated
    ULONG  Illuminance;     // Lux
} HID_ALS_INPUT;
#pragma pack(pop)

// Standard Microsoft HID Sensor Usage Table (Page 0x20) Report Descriptor
// Collection 1: 3D Accelerometer (Usage 0x73)
// Collection 2: Ambient Light Sensor (Usage 0x41)
static const UCHAR gHidReportDescriptor[] = {
    // ===== Report ID 1: 3D Accelerometer =====
    0x05, 0x20,                   // Usage Page (Sensor)
    0x09, 0x73,                   // Usage (Motion: Accelerometer 3D)
    0xA1, 0x01,                   // Collection (Application)
    0x85, REPORT_ID_ACCEL,        //   Report ID (1)

    // Feature Report (11 bytes after Report ID)
    0x0A, 0x09, 0x03,             //   Usage (Property: Sensor Connection Type)
    0x15, 0x00, 0x25, 0x02,       //   Logical Min (0), Max (2)
    0x75, 0x08, 0x95, 0x01,       //   Report Size (8), Count (1)
    0xA1, 0x02,                   //   Collection (Logical)
    0x0A, 0x30, 0x08,             //     Usage (Connection Type: PC Integrated)
    0x0A, 0x31, 0x08,             //     Usage (Connection Type: PC Attached)
    0x0A, 0x32, 0x08,             //     Usage (Connection Type: PC External)
    0xB1, 0x00,                   //     Feature (Data, Array, Abs)
    0xC0,                         //   End Collection

    0x0A, 0x16, 0x03,             //   Usage (Property: Reporting State)
    0x15, 0x00, 0x25, 0x05,       //   Logical Min (0), Max (5)
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x40, 0x08,             //     No Events
    0x0A, 0x41, 0x08,             //     All Events
    0x0A, 0x42, 0x08,             //     Threshold Events
    0x0A, 0x43, 0x08,             //     No Events Wake
    0x0A, 0x44, 0x08,             //     All Events Wake
    0x0A, 0x45, 0x08,             //     Threshold Events Wake
    0xB1, 0x00,
    0xC0,

    0x0A, 0x19, 0x03,             //   Usage (Property: Power State)
    0x15, 0x00, 0x25, 0x05,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x50, 0x08,             //     Undefined
    0x0A, 0x51, 0x08,             //     D0 Full Power
    0x0A, 0x52, 0x08,             //     D1 Low Power
    0x0A, 0x53, 0x08,             //     D2 Standby
    0x0A, 0x54, 0x08,             //     D3 Sleep
    0x0A, 0x55, 0x08,             //     D4 Power Off
    0xB1, 0x00,
    0xC0,

    0x0A, 0x01, 0x02,             //   Usage (Event: Sensor State)
    0x15, 0x00, 0x25, 0x06,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x00, 0x08,             //     Undefined
    0x0A, 0x01, 0x08,             //     Ready
    0x0A, 0x02, 0x08,             //     Not Available
    0x0A, 0x03, 0x08,             //     No Data
    0x0A, 0x04, 0x08,             //     Initializing
    0x0A, 0x05, 0x08,             //     Access Denied
    0x0A, 0x06, 0x08,             //     Error
    0xB1, 0x00,
    0xC0,

    0x0A, 0x0E, 0x03,             //   Usage (Property: Report Interval)
    0x15, 0x00,                   //   Logical Min (0)
    0x27, 0xFF, 0xFF, 0xFF, 0x7F, //   Logical Max (0x7FFFFFFF)
    0x75, 0x20, 0x95, 0x01,       //   32-bit
    0x55, 0x00,                   //   Unit Exponent (0)
    0xB1, 0x02,                   //   Feature (Data, Var, Abs)

    0x0A, 0x52, 0x14,             //   Usage (Data Field: Acceleration Axis | Mod: Change Sensitivity Abs)
    0x15, 0x00,
    0x26, 0xFF, 0x7F,
    0x75, 0x10, 0x95, 0x01,       //   16-bit
    0x55, 0x0D,                   //   Unit Exponent (-3 = 0.001 G)
    0xB1, 0x02,

    // Input Report (8 bytes after Report ID)
    0x0A, 0x01, 0x02,             //   Usage (Event: Sensor State)
    0x15, 0x00, 0x25, 0x06,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x00, 0x08,
    0x0A, 0x01, 0x08,
    0x0A, 0x02, 0x08,
    0x0A, 0x03, 0x08,
    0x0A, 0x04, 0x08,
    0x0A, 0x05, 0x08,
    0x0A, 0x06, 0x08,
    0x81, 0x00,                   //     Input (Data, Array, Abs)
    0xC0,

    0x0A, 0x02, 0x02,             //   Usage (Event: Sensor Event)
    0x15, 0x00, 0x25, 0x05,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x10, 0x08,             //     Unknown
    0x0A, 0x11, 0x08,             //     State Changed
    0x0A, 0x12, 0x08,             //     Property Changed
    0x0A, 0x13, 0x08,             //     Data Updated
    0x0A, 0x14, 0x08,             //     Poll Response
    0x0A, 0x15, 0x08,             //     Change Sensitivity
    0x81, 0x00,
    0xC0,

    0x0A, 0x53, 0x04,             //   Usage (Data Field: Acceleration Axis X)
    0x0A, 0x54, 0x04,             //   Usage (Data Field: Acceleration Axis Y)
    0x0A, 0x55, 0x04,             //   Usage (Data Field: Acceleration Axis Z)
    0x16, 0x01, 0x80,             //   Logical Min (-32767)
    0x26, 0xFF, 0x7F,             //   Logical Max (+32767)
    0x75, 0x10, 0x95, 0x03,       //   3 x 16-bit signed
    0x55, 0x0D,                   //   Unit Exponent (-3 = 0.001 G)
    0x81, 0x02,                   //   Input (Data, Var, Abs)
    0xC0,                         // End Collection (Accelerometer)

    // ===== Report ID 2: Ambient Light Sensor =====
    0x05, 0x20,                   // Usage Page (Sensor)
    0x09, 0x41,                   // Usage (Light: Ambient Light)
    0xA1, 0x01,                   // Collection (Application)
    0x85, REPORT_ID_ALS,          //   Report ID (2)

    // Feature Report (11 bytes after Report ID)
    0x0A, 0x09, 0x03,             //   Usage (Property: Sensor Connection Type)
    0x15, 0x00, 0x25, 0x02,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x30, 0x08,
    0x0A, 0x31, 0x08,
    0x0A, 0x32, 0x08,
    0xB1, 0x00,
    0xC0,

    0x0A, 0x16, 0x03,             //   Usage (Property: Reporting State)
    0x15, 0x00, 0x25, 0x05,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x40, 0x08,
    0x0A, 0x41, 0x08,
    0x0A, 0x42, 0x08,
    0x0A, 0x43, 0x08,
    0x0A, 0x44, 0x08,
    0x0A, 0x45, 0x08,
    0xB1, 0x00,
    0xC0,

    0x0A, 0x19, 0x03,             //   Usage (Property: Power State)
    0x15, 0x00, 0x25, 0x05,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x50, 0x08,
    0x0A, 0x51, 0x08,
    0x0A, 0x52, 0x08,
    0x0A, 0x53, 0x08,
    0x0A, 0x54, 0x08,
    0x0A, 0x55, 0x08,
    0xB1, 0x00,
    0xC0,

    0x0A, 0x01, 0x02,             //   Usage (Event: Sensor State)
    0x15, 0x00, 0x25, 0x06,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x00, 0x08,
    0x0A, 0x01, 0x08,
    0x0A, 0x02, 0x08,
    0x0A, 0x03, 0x08,
    0x0A, 0x04, 0x08,
    0x0A, 0x05, 0x08,
    0x0A, 0x06, 0x08,
    0xB1, 0x00,
    0xC0,

    0x0A, 0x0E, 0x03,             //   Usage (Property: Report Interval)
    0x15, 0x00,
    0x27, 0xFF, 0xFF, 0xFF, 0x7F,
    0x75, 0x20, 0x95, 0x01,
    0x55, 0x00,
    0xB1, 0x02,

    0x0A, 0xD1, 0x24,             //   Usage (Data Field: Light Illuminance | Mod: Change Sensitivity Rel Pct)
    0x15, 0x00,
    0x26, 0xFF, 0x7F,
    0x75, 0x10, 0x95, 0x01,
    0x55, 0x0E,                   //   Unit Exponent (-2 = 0.01%)
    0xB1, 0x02,

    // Input Report (6 bytes after Report ID)
    0x0A, 0x01, 0x02,             //   Usage (Event: Sensor State)
    0x15, 0x00, 0x25, 0x06,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x00, 0x08,
    0x0A, 0x01, 0x08,
    0x0A, 0x02, 0x08,
    0x0A, 0x03, 0x08,
    0x0A, 0x04, 0x08,
    0x0A, 0x05, 0x08,
    0x0A, 0x06, 0x08,
    0x81, 0x00,
    0xC0,

    0x0A, 0x02, 0x02,             //   Usage (Event: Sensor Event)
    0x15, 0x00, 0x25, 0x05,
    0x75, 0x08, 0x95, 0x01,
    0xA1, 0x02,
    0x0A, 0x10, 0x08,
    0x0A, 0x11, 0x08,
    0x0A, 0x12, 0x08,
    0x0A, 0x13, 0x08,
    0x0A, 0x14, 0x08,
    0x0A, 0x15, 0x08,
    0x81, 0x00,
    0xC0,

    0x0A, 0xD1, 0x04,             //   Usage (Data Field: Light Illuminance)
    0x15, 0x00,
    0x27, 0xFF, 0xFF, 0xFF, 0x7F,
    0x75, 0x20, 0x95, 0x01,       //   32-bit unsigned Lux
    0x55, 0x00,
    0x81, 0x02,
    0xC0                          // End Collection (Ambient Light)
};

static const HID_DESCRIPTOR gHidDescriptor = {
    sizeof(HID_DESCRIPTOR),
    HID_HID_DESCRIPTOR_TYPE,
    0x0101,
    0x00,
    0x01,
    { { HID_REPORT_DESCRIPTOR_TYPE, sizeof(gHidReportDescriptor) } }
};

typedef struct _SANTONI_SNS_EXT {
    PUCHAR           TlmmBase;
    ULONG            TlmmSize;

    ACCEL_CHIP       AccelChip;
    UCHAR            AccelAddr;
    ALS_CHIP         AlsChip;
    UCHAR            AlsAddr;

    HID_ACCEL_FEATURE AccelFeat;
    HID_ALS_FEATURE   AlsFeat;

    SHORT            LastAx;
    SHORT            LastAy;
    SHORT            LastAz;
    ULONG            LastLux;
    ULONG            TickCount;

    KSPIN_LOCK       Lock;
    LIST_ENTRY       PendingReads;

    KTIMER           PollTimer;
    KDPC             PollDpc;
    PIO_WORKITEM     PollWorkItem;
    LONG             WorkQueued;
    BOOLEAN          Started;
    BOOLEAN          Stopping;

    ULONG            DbgScanLo;
    ULONG            DbgScanHi;
    ULONG            DbgScan6Lo;
    ULONG            DbgScan6Hi;
    ULONG            SdaPin;
    ULONG            SclPin;
} SANTONI_SNS_EXT, *PSANTONI_SNS_EXT;

static __inline PSANTONI_SNS_EXT GetExt(PDEVICE_OBJECT DevObj)
{
    return (PSANTONI_SNS_EXT)((PHID_DEVICE_EXTENSION)DevObj->DeviceExtension)->MiniDeviceExtension;
}

static __inline PDEVICE_OBJECT GetNextDev(PDEVICE_OBJECT DevObj)
{
    return ((PHID_DEVICE_EXTENSION)DevObj->DeviceExtension)->NextDeviceObject;
}

static VOID WriteRegDword(PCWSTR Name, ULONG Val)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"SantoniSensors", Name, REG_DWORD, &Val, sizeof(Val));
}

// ============================================================================
// Software Open-Drain I2C on TLMM GPIO (100 kHz, immune to BLSP/ADSP XPU)
// ============================================================================

static __inline VOID I2cDelay(VOID)
{
    KeStallExecutionProcessor(5); // ~100 kHz
}

static __inline VOID SdaHigh(PSANTONI_SNS_EXT Ext)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_CFG(Ext->SdaPin)), GPIO_CFG_INPUT_PU);
}

static __inline VOID SdaLow(PSANTONI_SNS_EXT Ext)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_IN_OUT(Ext->SdaPin)), 0);
    WRITE_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_CFG(Ext->SdaPin)), GPIO_CFG_OUTPUT_LOW);
}

static __inline VOID SclHigh(PSANTONI_SNS_EXT Ext)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_CFG(Ext->SclPin)), GPIO_CFG_INPUT_PU);
}

static __inline VOID SclLow(PSANTONI_SNS_EXT Ext)
{
    WRITE_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_IN_OUT(Ext->SclPin)), 0);
    WRITE_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_CFG(Ext->SclPin)), GPIO_CFG_OUTPUT_LOW);
}

static __inline BOOLEAN SdaRead(PSANTONI_SNS_EXT Ext)
{
    return (READ_REGISTER_ULONG((volatile ULONG *)(Ext->TlmmBase + TLMM_GPIO_IN_OUT(Ext->SdaPin))) & 1UL) != 0;
}

static VOID I2cStart(PSANTONI_SNS_EXT Ext)
{
    SdaHigh(Ext); SclHigh(Ext); I2cDelay();
    SdaLow(Ext);  I2cDelay();
    SclLow(Ext);  I2cDelay();
}

static VOID I2cStop(PSANTONI_SNS_EXT Ext)
{
    SdaLow(Ext);  I2cDelay();
    SclHigh(Ext); I2cDelay();
    SdaHigh(Ext); I2cDelay();
}

static BOOLEAN I2cWriteByte(PSANTONI_SNS_EXT Ext, UCHAR Byte)
{
    for (int i = 7; i >= 0; i--) {
        if ((Byte >> i) & 1) SdaHigh(Ext); else SdaLow(Ext);
        I2cDelay();
        SclHigh(Ext); I2cDelay();
        SclLow(Ext);  I2cDelay();
    }
    SdaHigh(Ext); I2cDelay();
    SclHigh(Ext); I2cDelay();
    BOOLEAN Ack = !SdaRead(Ext);
    SclLow(Ext);  I2cDelay();
    return Ack;
}

static UCHAR I2cReadByte(PSANTONI_SNS_EXT Ext, BOOLEAN SendAck)
{
    UCHAR Val = 0;
    SdaHigh(Ext);
    for (int i = 7; i >= 0; i--) {
        I2cDelay();
        SclHigh(Ext); I2cDelay();
        if (SdaRead(Ext)) Val |= (UCHAR)(1U << i);
        SclLow(Ext);
    }
    if (SendAck) SdaLow(Ext); else SdaHigh(Ext);
    I2cDelay();
    SclHigh(Ext); I2cDelay();
    SclLow(Ext);  I2cDelay();
    SdaHigh(Ext);
    return Val;
}

static BOOLEAN I2cProbeAddr(PSANTONI_SNS_EXT Ext, UCHAR Addr7)
{
    I2cStart(Ext);
    BOOLEAN Ack = I2cWriteByte(Ext, (UCHAR)((Addr7 << 1) | 0));
    I2cStop(Ext);
    return Ack;
}

static BOOLEAN I2cWriteReg(PSANTONI_SNS_EXT Ext, UCHAR Addr7, UCHAR Reg, UCHAR Val)
{
    I2cStart(Ext);
    BOOLEAN Ok = I2cWriteByte(Ext, (UCHAR)(Addr7 << 1)) &&
                 I2cWriteByte(Ext, Reg) &&
                 I2cWriteByte(Ext, Val);
    I2cStop(Ext);
    return Ok;
}

static BOOLEAN I2cReadRegs(PSANTONI_SNS_EXT Ext, UCHAR Addr7, UCHAR Reg, UCHAR *Buf, ULONG Len)
{
    I2cStart(Ext);
    if (!I2cWriteByte(Ext, (UCHAR)(Addr7 << 1)) || !I2cWriteByte(Ext, Reg)) {
        I2cStop(Ext);
        return FALSE;
    }
    I2cStart(Ext);
    if (!I2cWriteByte(Ext, (UCHAR)((Addr7 << 1) | 1))) {
        I2cStop(Ext);
        return FALSE;
    }
    for (ULONG i = 0; i < Len; i++) {
        Buf[i] = I2cReadByte(Ext, (i + 1) < Len);
    }
    I2cStop(Ext);
    return TRUE;
}

// ============================================================================
// Sensor Auto-Detection & Readout (BMI160 / ICM20607 / LSM6DS3 / BMA2x2 + STK3310 / LTR559)
// ============================================================================

static VOID ProbeAndInitSensors(PSANTONI_SNS_EXT Ext)
{
    Ext->AccelChip = AccelNone;
    Ext->AlsChip   = AlsNone;
    Ext->SdaPin    = GPIO_SDA;
    Ext->SclPin    = GPIO_SCL;

    // Bus recovery: 9 SCL pulses + STOP
    SdaHigh(Ext);
    for (int i = 0; i < 9; i++) {
        SclHigh(Ext); I2cDelay();
        SclLow(Ext);  I2cDelay();
    }
    I2cStop(Ext);

    // Full I2C scan on GPIO 22/23 for diagnostics
    ULONG Lo = 0, Hi = 0;
    for (UCHAR a = 0x08; a <= 0x77; a++) {
        if (I2cProbeAddr(Ext, a)) {
            if (a < 32) Lo |= (1UL << a);
            else if (a < 64) Hi |= (1UL << (a - 32));
            else Ext->DbgScan6Lo |= (1UL << (a - 64));
        }
    }
    Ext->DbgScanLo = Lo;
    Ext->DbgScanHi = Hi;

    // 1. Detect Accelerometer
    UCHAR Id = 0;
    // Try BMI160 (0x68, 0x69): CHIP_ID @ 0x00 == 0xD1
    for (UCHAR a = 0x68; a <= 0x69 && Ext->AccelChip == AccelNone; a++) {
        if (I2cReadRegs(Ext, a, 0x00, &Id, 1) && Id == 0xD1) {
            I2cWriteReg(Ext, a, 0x7E, 0x11); // ACC_NORMAL_MODE
            KeStallExecutionProcessor(5000);
            I2cWriteReg(Ext, a, 0x41, 0x03); // +/- 2G
            Ext->AccelChip = AccelBmi160;
            Ext->AccelAddr = a;
        }
    }
    // Try ICM20607 / MPU6500 / ICM20602 (0x68, 0x69): WHO_AM_I @ 0x75
    for (UCHAR a = 0x68; a <= 0x69 && Ext->AccelChip == AccelNone; a++) {
        if (I2cReadRegs(Ext, a, 0x75, &Id, 1) && Id != 0x00 && Id != 0xFF) {
            I2cWriteReg(Ext, a, 0x6B, 0x00); // Wake up
            KeStallExecutionProcessor(10000);
            I2cWriteReg(Ext, a, 0x1C, 0x00); // +/- 2G
            Ext->AccelChip = AccelIcm20607;
            Ext->AccelAddr = a;
        }
    }
    // Try LSM6DS3 / LSM6DSM (0x6A, 0x6B): WHO_AM_I @ 0x0F == 0x69 / 0x6A
    for (UCHAR a = 0x6A; a <= 0x6B && Ext->AccelChip == AccelNone; a++) {
        if (I2cReadRegs(Ext, a, 0x0F, &Id, 1) && (Id == 0x69 || Id == 0x6A)) {
            I2cWriteReg(Ext, a, 0x10, 0x40); // 104 Hz, +/- 2G
            Ext->AccelChip = AccelLsm6ds3;
            Ext->AccelAddr = a;
        }
    }
    // Try BMA2x2 (0x18, 0x19): CHIP_ID @ 0x00 == 0xFA / 0xF8 / 0xFB
    for (UCHAR a = 0x18; a <= 0x19 && Ext->AccelChip == AccelNone; a++) {
        if (I2cReadRegs(Ext, a, 0x00, &Id, 1) && (Id == 0xFA || Id == 0xF8 || Id == 0xFB)) {
            I2cWriteReg(Ext, a, 0x11, 0x00); // Normal mode
            I2cWriteReg(Ext, a, 0x0F, 0x03); // +/- 2G
            Ext->AccelChip = AccelBma2x2;
            Ext->AccelAddr = a;
        }
    }

    // 2. Detect Ambient Light Sensor
    // Try STK3310 / STK3311 (0x48): PDT_ID @ 0x3E
    if (I2cReadRegs(Ext, 0x48, 0x3E, &Id, 1) && Id != 0x00 && Id != 0xFF) {
        I2cWriteReg(Ext, 0x48, 0x02, 0x38); // ALSCTRL: 64x gain, IT=25ms
        I2cWriteReg(Ext, 0x48, 0x00, 0x02); // STATE: EN_ALS
        Ext->AlsChip = AlsStk3310;
        Ext->AlsAddr = 0x48;
    }
    // Try LTR559 (0x23): PART_ID @ 0x86
    if (Ext->AlsChip == AlsNone && I2cReadRegs(Ext, 0x23, 0x86, &Id, 1) && Id != 0x00 && Id != 0xFF) {
        I2cWriteReg(Ext, 0x23, 0x80, 0x01); // ALS_CONTR: Active
        Ext->AlsChip = AlsLtr559;
        Ext->AlsAddr = 0x23;
    }

    WriteRegDword(L"DbgScanLo",   Ext->DbgScanLo);
    WriteRegDword(L"DbgScanHi",   Ext->DbgScanHi);
    WriteRegDword(L"DbgScan64",   Ext->DbgScan6Lo);
    WriteRegDword(L"DbgAccelChip",(ULONG)Ext->AccelChip);
    WriteRegDword(L"DbgAccelAddr",(ULONG)Ext->AccelAddr);
    WriteRegDword(L"DbgAlsChip",  (ULONG)Ext->AlsChip);
    WriteRegDword(L"DbgAlsAddr",  (ULONG)Ext->AlsAddr);
}

static VOID ReadAccelSample(PSANTONI_SNS_EXT Ext)
{
    UCHAR Raw[6];
    LONG  Rx = 0, Ry = 0, Rz = 16384;

    switch (Ext->AccelChip) {
        case AccelBmi160:
            if (!I2cReadRegs(Ext, Ext->AccelAddr, 0x12, Raw, 6)) return;
            Rx = (SHORT)((USHORT)Raw[0] | ((USHORT)Raw[1] << 8));
            Ry = (SHORT)((USHORT)Raw[2] | ((USHORT)Raw[3] << 8));
            Rz = (SHORT)((USHORT)Raw[4] | ((USHORT)Raw[5] << 8));
            break;

        case AccelIcm20607:
            if (!I2cReadRegs(Ext, Ext->AccelAddr, 0x3B, Raw, 6)) return;
            Rx = (SHORT)(((USHORT)Raw[0] << 8) | (USHORT)Raw[1]);
            Ry = (SHORT)(((USHORT)Raw[2] << 8) | (USHORT)Raw[3]);
            Rz = (SHORT)(((USHORT)Raw[4] << 8) | (USHORT)Raw[5]);
            break;

        case AccelLsm6ds3:
            if (!I2cReadRegs(Ext, Ext->AccelAddr, 0x28, Raw, 6)) return;
            Rx = (SHORT)((USHORT)Raw[0] | ((USHORT)Raw[1] << 8));
            Ry = (SHORT)((USHORT)Raw[2] | ((USHORT)Raw[3] << 8));
            Rz = (SHORT)((USHORT)Raw[4] | ((USHORT)Raw[5] << 8));
            break;

        case AccelBma2x2:
            if (!I2cReadRegs(Ext, Ext->AccelAddr, 0x02, Raw, 6)) return;
            Rx = ((SHORT)((USHORT)Raw[0] | ((USHORT)Raw[1] << 8))) >> 4;
            Ry = ((SHORT)((USHORT)Raw[2] | ((USHORT)Raw[3] << 8))) >> 4;
            Rz = ((SHORT)((USHORT)Raw[4] | ((USHORT)Raw[5] << 8))) >> 4;
            Rx *= 16; Ry *= 16; Rz *= 16; // scale to 16384 LSB/G
            break;

        default:
            return;
    }

    // Convert 16384 LSB/G -> milli-G (1000 = 1.0 G)
    // Windows HID Sensor coordinate convention (portrait phone):
    // +X = right, +Y = top, +Z = out of screen (resting flat on back -> Z = -1000 mG)
    Ext->LastAx = (SHORT)((Rx * 1000L) / 16384L);
    Ext->LastAy = (SHORT)((Ry * 1000L) / 16384L);
    Ext->LastAz = (SHORT)((Rz * 1000L) / 16384L);
}

static VOID ReadAlsSample(PSANTONI_SNS_EXT Ext)
{
    UCHAR Raw[4];
    switch (Ext->AlsChip) {
        case AlsStk3310:
            if (!I2cReadRegs(Ext, Ext->AlsAddr, 0x13, Raw, 2)) return;
            Ext->LastLux = ((ULONG)Raw[0] << 8) | (ULONG)Raw[1];
            break;

        case AlsLtr559:
            if (!I2cReadRegs(Ext, Ext->AlsAddr, 0x88, Raw, 4)) return;
            Ext->LastLux = ((ULONG)Raw[2] | ((ULONG)Raw[3] << 8));
            break;

        default:
            break;
    }
}

// ============================================================================
// Pending HID Read IRP Delivery & 100 ms Polling Work Item
// ============================================================================

static VOID ReadCancelRoutine(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    PSANTONI_SNS_EXT Ext = GetExt(DevObj);
    KIRQL OldIrql;

    IoReleaseCancelSpinLock(Irp->CancelIrql);
    KeAcquireSpinLock(&Ext->Lock, &OldIrql);
    RemoveEntryList(&Irp->Tail.Overlay.ListEntry);
    KeReleaseSpinLock(&Ext->Lock, OldIrql);

    Irp->IoStatus.Status      = STATUS_CANCELLED;
    Irp->IoStatus.Information = 0;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static PIRP DequeueReadIrpLocked(PSANTONI_SNS_EXT Ext)
{
    while (!IsListEmpty(&Ext->PendingReads)) {
        PLIST_ENTRY E = RemoveHeadList(&Ext->PendingReads);
        PIRP Irp = CONTAINING_RECORD(E, IRP, Tail.Overlay.ListEntry);
        if (IoSetCancelRoutine(Irp, NULL) != NULL) {
            return Irp;
        }
        InitializeListHead(&Irp->Tail.Overlay.ListEntry);
    }
    return NULL;
}

static VOID CompleteReadWithReport(PIRP Irp, const VOID *Report, ULONG Len)
{
    PIO_STACK_LOCATION Sp = IoGetCurrentIrpStackLocation(Irp);
    ULONG OutLen = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID OutBuf = Irp->UserBuffer;

    if (OutBuf == NULL || OutLen < Len) {
        Irp->IoStatus.Status      = STATUS_BUFFER_TOO_SMALL;
        Irp->IoStatus.Information = 0;
    } else {
        RtlCopyMemory(OutBuf, Report, Len);
        Irp->IoStatus.Status      = STATUS_SUCCESS;
        Irp->IoStatus.Information = Len;
    }
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
}

static VOID PollWorkItemRoutine(PDEVICE_OBJECT DevObj, PVOID Context)
{
    UNREFERENCED_PARAMETER(DevObj);
    PSANTONI_SNS_EXT Ext = (PSANTONI_SNS_EXT)Context;

    if (Ext->Started && !Ext->Stopping && Ext->TlmmBase != NULL) {
        Ext->TickCount++;
        ReadAccelSample(Ext);
        if ((Ext->TickCount % 5) == 0) {
            ReadAlsSample(Ext);
        }

        // Persist sample once every 2 seconds for easy verification
        if ((Ext->TickCount % 20) == 1) {
            WriteRegDword(L"DbgAx",  (ULONG)(LONG)Ext->LastAx);
            WriteRegDword(L"DbgAy",  (ULONG)(LONG)Ext->LastAy);
            WriteRegDword(L"DbgAz",  (ULONG)(LONG)Ext->LastAz);
            WriteRegDword(L"DbgLux", Ext->LastLux);
        }

        // Complete a pending HID read with Accel (and ALS every 5th tick)
        KIRQL OldIrql;
        PIRP  IrpAccel = NULL;
        PIRP  IrpAls   = NULL;

        KeAcquireSpinLock(&Ext->Lock, &OldIrql);
        if (Ext->AccelChip != AccelNone) {
            IrpAccel = DequeueReadIrpLocked(Ext);
        }
        if (Ext->AlsChip != AlsNone && (Ext->TickCount % 5) == 0) {
            IrpAls = DequeueReadIrpLocked(Ext);
        }
        KeReleaseSpinLock(&Ext->Lock, OldIrql);

        if (IrpAccel != NULL) {
            HID_ACCEL_INPUT Rpt;
            Rpt.ReportId    = REPORT_ID_ACCEL;
            Rpt.SensorState = 2; // Ready
            Rpt.SensorEvent = 3; // Data Updated
            Rpt.AccelX      = Ext->LastAx;
            Rpt.AccelY      = Ext->LastAy;
            Rpt.AccelZ      = Ext->LastAz;
            CompleteReadWithReport(IrpAccel, &Rpt, sizeof(Rpt));
        }
        if (IrpAls != NULL) {
            HID_ALS_INPUT Rpt;
            Rpt.ReportId    = REPORT_ID_ALS;
            Rpt.SensorState = 2; // Ready
            Rpt.SensorEvent = 3; // Data Updated
            Rpt.Illuminance = Ext->LastLux;
            CompleteReadWithReport(IrpAls, &Rpt, sizeof(Rpt));
        }
    }

    InterlockedExchange(&Ext->WorkQueued, 0);
}

static VOID PollTimerDpc(PKDPC Dpc, PVOID DeferredContext, PVOID Arg1, PVOID Arg2)
{
    UNREFERENCED_PARAMETER(Dpc);
    UNREFERENCED_PARAMETER(Arg1);
    UNREFERENCED_PARAMETER(Arg2);
    PSANTONI_SNS_EXT Ext = (PSANTONI_SNS_EXT)DeferredContext;
    if (Ext->Started && !Ext->Stopping && Ext->PollWorkItem != NULL) {
        if (InterlockedCompareExchange(&Ext->WorkQueued, 1, 0) == 0) {
            IoQueueWorkItem(Ext->PollWorkItem, PollWorkItemRoutine, DelayedWorkQueue, Ext);
        }
    }
}

// ============================================================================
// HID Minidriver Internal Device Control
// ============================================================================

static NTSTATUS DispatchInternalIoctl(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    PSANTONI_SNS_EXT   Ext  = GetExt(DevObj);
    PIO_STACK_LOCATION Sp   = IoGetCurrentIrpStackLocation(Irp);
    ULONG              Code = Sp->Parameters.DeviceIoControl.IoControlCode;
    ULONG              OutLen = Sp->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID              OutBuf = Irp->UserBuffer;
    NTSTATUS           Status = STATUS_SUCCESS;
    ULONG_PTR          Info   = 0;

    switch (Code) {
        case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
            if (OutBuf == NULL || OutLen < sizeof(gHidDescriptor)) {
                Status = STATUS_BUFFER_TOO_SMALL;
            } else {
                RtlCopyMemory(OutBuf, &gHidDescriptor, sizeof(gHidDescriptor));
                Info = sizeof(gHidDescriptor);
            }
            break;

        case IOCTL_HID_GET_REPORT_DESCRIPTOR:
            if (OutBuf == NULL || OutLen < sizeof(gHidReportDescriptor)) {
                Status = STATUS_BUFFER_TOO_SMALL;
            } else {
                RtlCopyMemory(OutBuf, gHidReportDescriptor, sizeof(gHidReportDescriptor));
                Info = sizeof(gHidReportDescriptor);
            }
            break;

        case IOCTL_HID_GET_DEVICE_ATTRIBUTES:
            if (OutBuf == NULL || OutLen < sizeof(HID_DEVICE_ATTRIBUTES)) {
                Status = STATUS_BUFFER_TOO_SMALL;
            } else {
                PHID_DEVICE_ATTRIBUTES Attr = (PHID_DEVICE_ATTRIBUTES)OutBuf;
                RtlZeroMemory(Attr, sizeof(*Attr));
                Attr->Size          = sizeof(HID_DEVICE_ATTRIBUTES);
                Attr->VendorID      = 0x5143; // "QC"
                Attr->ProductID     = 0x0160;
                Attr->VersionNumber = 0x0100;
                Info = sizeof(HID_DEVICE_ATTRIBUTES);
            }
            break;

        case IOCTL_HID_GET_FEATURE: {
            PHID_XFER_PACKET Pkt = (PHID_XFER_PACKET)OutBuf;
            if (Pkt == NULL || Pkt->reportBuffer == NULL) {
                Status = STATUS_INVALID_PARAMETER;
            } else if (Pkt->reportId == REPORT_ID_ACCEL && Pkt->reportBufferLen >= sizeof(HID_ACCEL_FEATURE)) {
                RtlCopyMemory(Pkt->reportBuffer, &Ext->AccelFeat, sizeof(HID_ACCEL_FEATURE));
                Info = sizeof(HID_ACCEL_FEATURE);
            } else if (Pkt->reportId == REPORT_ID_ALS && Pkt->reportBufferLen >= sizeof(HID_ALS_FEATURE)) {
                RtlCopyMemory(Pkt->reportBuffer, &Ext->AlsFeat, sizeof(HID_ALS_FEATURE));
                Info = sizeof(HID_ALS_FEATURE);
            } else {
                Status = STATUS_INVALID_PARAMETER;
            }
            break;
        }

        case IOCTL_HID_SET_FEATURE: {
            PHID_XFER_PACKET Pkt = (PHID_XFER_PACKET)OutBuf;
            if (Pkt == NULL || Pkt->reportBuffer == NULL) {
                Status = STATUS_INVALID_PARAMETER;
            } else if (Pkt->reportId == REPORT_ID_ACCEL && Pkt->reportBufferLen >= sizeof(HID_ACCEL_FEATURE)) {
                RtlCopyMemory(&Ext->AccelFeat, Pkt->reportBuffer, sizeof(HID_ACCEL_FEATURE));
                Ext->AccelFeat.ReportId = REPORT_ID_ACCEL;
                Info = sizeof(HID_ACCEL_FEATURE);
            } else if (Pkt->reportId == REPORT_ID_ALS && Pkt->reportBufferLen >= sizeof(HID_ALS_FEATURE)) {
                RtlCopyMemory(&Ext->AlsFeat, Pkt->reportBuffer, sizeof(HID_ALS_FEATURE));
                Ext->AlsFeat.ReportId = REPORT_ID_ALS;
                Info = sizeof(HID_ALS_FEATURE);
            } else {
                Status = STATUS_INVALID_PARAMETER;
            }
            break;
        }

        case IOCTL_HID_GET_INPUT_REPORT: {
            PHID_XFER_PACKET Pkt = (PHID_XFER_PACKET)OutBuf;
            if (Pkt == NULL || Pkt->reportBuffer == NULL) {
                Status = STATUS_INVALID_PARAMETER;
            } else if (Pkt->reportId == REPORT_ID_ACCEL && Pkt->reportBufferLen >= sizeof(HID_ACCEL_INPUT)) {
                HID_ACCEL_INPUT Rpt = { REPORT_ID_ACCEL, 2, 4, Ext->LastAx, Ext->LastAy, Ext->LastAz };
                RtlCopyMemory(Pkt->reportBuffer, &Rpt, sizeof(Rpt));
                Info = sizeof(Rpt);
            } else if (Pkt->reportId == REPORT_ID_ALS && Pkt->reportBufferLen >= sizeof(HID_ALS_INPUT)) {
                HID_ALS_INPUT Rpt = { REPORT_ID_ALS, 2, 4, Ext->LastLux };
                RtlCopyMemory(Pkt->reportBuffer, &Rpt, sizeof(Rpt));
                Info = sizeof(Rpt);
            } else {
                Status = STATUS_INVALID_PARAMETER;
            }
            break;
        }

        case IOCTL_HID_READ_REPORT: {
            KIRQL OldIrql;
            KeAcquireSpinLock(&Ext->Lock, &OldIrql);
            if (Ext->Stopping) {
                KeReleaseSpinLock(&Ext->Lock, OldIrql);
                Status = STATUS_CANCELLED;
                break;
            }
            IoMarkIrpPending(Irp);
            IoSetCancelRoutine(Irp, ReadCancelRoutine);
            if (Irp->Cancel && IoSetCancelRoutine(Irp, NULL) != NULL) {
                KeReleaseSpinLock(&Ext->Lock, OldIrql);
                Status = STATUS_CANCELLED;
                break;
            }
            InsertTailList(&Ext->PendingReads, &Irp->Tail.Overlay.ListEntry);
            KeReleaseSpinLock(&Ext->Lock, OldIrql);
            return STATUS_PENDING;
        }

        default:
            Status = STATUS_NOT_SUPPORTED;
            break;
    }

    Irp->IoStatus.Status      = Status;
    Irp->IoStatus.Information = Info;
    IoCompleteRequest(Irp, IO_NO_INCREMENT);
    return Status;
}

// ============================================================================
// PnP / Power / AddDevice / DriverEntry
// ============================================================================

static NTSTATUS ForwardSyncCompletion(PDEVICE_OBJECT DevObj, PIRP Irp, PVOID Ctx)
{
    UNREFERENCED_PARAMETER(DevObj);
    UNREFERENCED_PARAMETER(Irp);
    KeSetEvent((PKEVENT)Ctx, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS ForwardSync(PDEVICE_OBJECT Lower, PIRP Irp)
{
    KEVENT Ev;
    KeInitializeEvent(&Ev, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(Irp);
    IoSetCompletionRoutine(Irp, ForwardSyncCompletion, &Ev, TRUE, TRUE, TRUE);
    NTSTATUS St = IoCallDriver(Lower, Irp);
    if (St == STATUS_PENDING) {
        KeWaitForSingleObject(&Ev, Executive, KernelMode, FALSE, NULL);
        St = Irp->IoStatus.Status;
    }
    return St;
}

static VOID StopHardware(PSANTONI_SNS_EXT Ext)
{
    KIRQL OldIrql;
    LIST_ENTRY CancelList;
    InitializeListHead(&CancelList);

    Ext->Stopping = TRUE;
    Ext->Started  = FALSE;
    KeCancelTimer(&Ext->PollTimer);
    KeFlushQueuedDpcs();

    // Wait briefly if work item is executing
    for (int i = 0; i < 100 && InterlockedCompareExchange(&Ext->WorkQueued, 0, 0) != 0; i++) {
        LARGE_INTEGER Interval;
        Interval.QuadPart = -10000LL; // 1 ms
        KeDelayExecutionThread(KernelMode, FALSE, &Interval);
    }

    KeAcquireSpinLock(&Ext->Lock, &OldIrql);
    PIRP Irp;
    while ((Irp = DequeueReadIrpLocked(Ext)) != NULL) {
        InsertTailList(&CancelList, &Irp->Tail.Overlay.ListEntry);
    }
    KeReleaseSpinLock(&Ext->Lock, OldIrql);

    while (!IsListEmpty(&CancelList)) {
        PLIST_ENTRY E = RemoveHeadList(&CancelList);
        PIRP P = CONTAINING_RECORD(E, IRP, Tail.Overlay.ListEntry);
        P->IoStatus.Status      = STATUS_CANCELLED;
        P->IoStatus.Information = 0;
        IoCompleteRequest(P, IO_NO_INCREMENT);
    }

    if (Ext->TlmmBase != NULL) {
        MmUnmapIoSpace(Ext->TlmmBase, Ext->TlmmSize);
        Ext->TlmmBase = NULL;
    }
}

static NTSTATUS DispatchPnp(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    PSANTONI_SNS_EXT   Ext = GetExt(DevObj);
    PIO_STACK_LOCATION Sp  = IoGetCurrentIrpStackLocation(Irp);
    NTSTATUS           St;

    switch (Sp->MinorFunction) {
        case IRP_MN_START_DEVICE:
            St = ForwardSync(GetNextDev(DevObj), Irp);
            if (NT_SUCCESS(St)) {
                PHYSICAL_ADDRESS Phys;
                Phys.QuadPart = TLMM_PHYS_BASE;
                Ext->TlmmSize = TLMM_PHYS_SIZE;
                Ext->TlmmBase = (PUCHAR)MmMapIoSpace(Phys, Ext->TlmmSize, MmNonCached);
                if (Ext->TlmmBase == NULL) {
                    St = STATUS_INSUFFICIENT_RESOURCES;
                } else {
                    ProbeAndInitSensors(Ext);
                    Ext->Stopping = FALSE;
                    Ext->Started  = TRUE;
                    LARGE_INTEGER Due;
                    Due.QuadPart = -1000000LL; // 100 ms
                    KeSetTimerEx(&Ext->PollTimer, Due, 100, &Ext->PollDpc);
                }
            }
            Irp->IoStatus.Status = St;
            IoCompleteRequest(Irp, IO_NO_INCREMENT);
            return St;

        case IRP_MN_STOP_DEVICE:
        case IRP_MN_SURPRISE_REMOVAL:
            StopHardware(Ext);
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(GetNextDev(DevObj), Irp);

        case IRP_MN_REMOVE_DEVICE:
            StopHardware(Ext);
            if (Ext->PollWorkItem != NULL) {
                IoFreeWorkItem(Ext->PollWorkItem);
                Ext->PollWorkItem = NULL;
            }
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(GetNextDev(DevObj), Irp);

        default:
            IoSkipCurrentIrpStackLocation(Irp);
            return IoCallDriver(GetNextDev(DevObj), Irp);
    }
}

static NTSTATUS DispatchPower(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    PoStartNextPowerIrp(Irp);
    IoSkipCurrentIrpStackLocation(Irp);
    return PoCallDriver(GetNextDev(DevObj), Irp);
}

static NTSTATUS DispatchPassThrough(PDEVICE_OBJECT DevObj, PIRP Irp)
{
    IoSkipCurrentIrpStackLocation(Irp);
    return IoCallDriver(GetNextDev(DevObj), Irp);
}

static NTSTATUS AddDevice(PDRIVER_OBJECT DriverObject, PDEVICE_OBJECT FunctionalDeviceObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
    PSANTONI_SNS_EXT Ext = GetExt(FunctionalDeviceObject);
    RtlZeroMemory(Ext, sizeof(*Ext));

    KeInitializeSpinLock(&Ext->Lock);
    InitializeListHead(&Ext->PendingReads);
    KeInitializeTimer(&Ext->PollTimer);
    KeInitializeDpc(&Ext->PollDpc, PollTimerDpc, Ext);
    Ext->PollWorkItem = IoAllocateWorkItem(FunctionalDeviceObject);

    // Default Feature Reports
    Ext->AccelFeat.ReportId       = REPORT_ID_ACCEL;
    Ext->AccelFeat.ConnectionType = 1; // PC Integrated
    Ext->AccelFeat.ReportingState = 2; // All Events
    Ext->AccelFeat.PowerState     = 2; // D0 Full Power
    Ext->AccelFeat.SensorState    = 2; // Ready
    Ext->AccelFeat.ReportInterval = 100;
    Ext->AccelFeat.Sensitivity    = 20;

    Ext->AlsFeat.ReportId         = REPORT_ID_ALS;
    Ext->AlsFeat.ConnectionType   = 1;
    Ext->AlsFeat.ReportingState   = 2;
    Ext->AlsFeat.PowerState       = 2;
    Ext->AlsFeat.SensorState      = 2;
    Ext->AlsFeat.ReportInterval   = 500;
    Ext->AlsFeat.Sensitivity      = 500;

    Ext->LastAz = -1000;
    Ext->LastLux = 200;

    FunctionalDeviceObject->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID Unload(PDRIVER_OBJECT DriverObject)
{
    UNREFERENCED_PARAMETER(DriverObject);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; i++) {
        DriverObject->MajorFunction[i] = DispatchPassThrough;
    }
    DriverObject->MajorFunction[IRP_MJ_PNP]                     = DispatchPnp;
    DriverObject->MajorFunction[IRP_MJ_POWER]                   = DispatchPower;
    DriverObject->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = DispatchInternalIoctl;
    DriverObject->DriverExtension->AddDevice                    = AddDevice;
    DriverObject->DriverUnload                                  = Unload;

    HID_MINIDRIVER_REGISTRATION Reg;
    RtlZeroMemory(&Reg, sizeof(Reg));
    Reg.Revision            = HID_REVISION;
    Reg.DriverObject        = DriverObject;
    Reg.RegistryPath        = RegistryPath;
    Reg.DeviceExtensionSize = sizeof(SANTONI_SNS_EXT);
    Reg.DevicesArePolled    = FALSE;

    return HidRegisterMinidriver(&Reg);
}
