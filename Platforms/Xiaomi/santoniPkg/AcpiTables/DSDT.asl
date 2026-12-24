//
// Stage 1 Minimal DSDT for Xiaomi Redmi 4X (santoni / Qualcomm MSM8940)
// Single boot CPU + UART only for initial WinPE RAMDISK bringup.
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
