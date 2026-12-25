//
// Minimal DSDT for Xiaomi Redmi 4X (santoni / Qualcomm MSM8940)
//
DefinitionBlock ("DSDT.aml", "DSDT", 2, "QCOM  ", "QSW8940 ", 3)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 0)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU1)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 1)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU2)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU3)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU4)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 4)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU5)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 5)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU6)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 6)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        Device (CPU7)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 7)
            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // eMMC (SDHCI1 @ 0x07824900)
        Device (SDC1)
        {
            Name (_HID, "QCOM2466")
            Name (_CID, "PNP0D40")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07824900, 0x00000500)
                Memory32Fixed (ReadWrite, 0x07824000, 0x00000800)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 155 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 170 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            Device (EMMC)
            {
                Name (_ADR, 8)
                Name (_RMV, 0)
            }
        }

        // MicroSD (SDHCI2 @ 0x07864900)
        Device (SDC2)
        {
            Name (_HID, "QCOM2466")
            Name (_CID, "PNP0D40")
            Name (_UID, 1)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x07864900, 0x00000500)
                Memory32Fixed (ReadWrite, 0x07864000, 0x00000800)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 157 }
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 253 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // USB HS (0x078DB100)
        Device (USB0)
        {
            Name (_HID, "PNP0D20")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078DB100, 0x00000300)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 166 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // FocalTech FT5336/FT5x06 Touchscreen (Standalone Direct-MMIO Mode)
        // - Memory[0]: BLSP1 QUP3 I2C v2 Controller (0x078B7000, 0x1000)
        // - Memory[1]: TLMM GPIO 64 (Reset) & GPIO 65 (INT) (0x01040000, 0x2000)
        Device (TCS0)
        {
            Name (_HID, "FTSC5346")
            Name (_CID, "MSHW1003")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078B7000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x01040000, 0x00002000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Physical Hardware Buttons (Power, Volume+, Volume-) via Direct-MMIO
        // - Memory[0]: TLMM GPIO 91 (Volume Up, active-low) @ 0x0105B000
        // - Memory[1]: SPMI Core (channel table @ +0x800)   @ 0x0200F000
        // - Memory[2]: SPMI Observer (PM8937 PON Power/Vol-) @ 0x02C00000
        Device (BTNS)
        {
            Name (_HID, "RIVA0001")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x0105B000, 0x00001000)
                Memory32Fixed (ReadWrite, 0x0200F000, 0x00002000)
                Memory32Fixed (ReadWrite, 0x02C00000, 0x00800000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // UART (0x078B0000)
        Device (UAR0)
        {
            Name (_HID, "QCOM241E")
            Name (_UID, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078B0000, 0x00001000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
    }
}
