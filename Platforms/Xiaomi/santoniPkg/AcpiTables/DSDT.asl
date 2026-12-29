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

            // Mark slot 0 memory function as non-removable so Windows sdbus.sys
            // probes the MicroSD card without requiring a TLMM GPIO CD driver.
            Device (SDCD)
            {
                Name (_ADR, 8)
                Name (_RMV, 0)
            }
        }

        // USB HS (0x078DB100 — Qualcomm ChipIdea CI13xxx EHCI Host + OTG + ULPI Femto PHY)
        Device (USB0)
        {
            Name (_HID, "PNP0D20")
            Name (_UID, 0)
            Name (_HRV, 1) // IntegratedTTSpeedInPortSc (enables Low/Full-Speed mice, keyboards, USB mics!)
            Name (_CCA, 0)

            OperationRegion (UCSR, SystemMemory, 0x078DB000, 0x400)
            Field (UCSR, DWordAcc, NoLock, Preserve)
            {
                Offset (0x90),
                AHBB, 32,   // USB_AHBBURST
                Offset (0x98),
                AHBM, 32,   // USB_AHBMODE
                Offset (0xA0),
                GCF2, 32,   // USB_GENCONFIG2
                Offset (0x170),
                ULPI, 32,   // USB_ULPI_VIEWPORT
                Offset (0x184),
                PTSC, 32,   // USB_PORTSC
                Offset (0x1A8),
                UMOD, 32,   // USB_USBMODE
                Offset (0x380),
                APFC, 32    // USB_HS_APF_CTRL
            }

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x078DB100, 0x00000300)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, ,, ) { 166 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }

            // Configure ChipIdea CI13xxx + SNPS Femto ULPI PHY for EHCI Host Mode
            Method (UINI, 0, Serialized)
            {
                Store (0x00000000, AHBB)
                Store (0x00000008, AHBM)
                Store (And (GCF2, 0xFFF7FFFF), GCF2)
                Store (And (APFC, 0xFFFFFFFE), APFC)
                Store (0x80000000, PTSC) // PORTSC_PTS_ULPI (required after HCRESET!)
                Store (0x00000013, UMOD) // Host Mode (CM=3) + Stream Disable (SDIS=1)
                Store (0x600B0006, ULPI) // ULPI OTG_CTRL_SET (0x0B): DP_PULLDOWN | DM_PULLDOWN
                \_SB.OTGC ()
            }

            Method (_INI, 0, Serialized)
            {
                UINI ()
            }

            // Microsoft EHCI/ChipIdea Post-Reset _DSM: restores ULPI PHY + Host Mode after every HCRESET
            Method (_DSM, 4, Serialized)
            {
                If (LEqual (Arg0, ToUUID ("ce2ee385-00e6-48cb-9f05-2edb927c4899")))
                {
                    If (LEqual (Arg2, 0))
                    {
                        Return (Buffer () { 0x03 })
                    }
                    If (LEqual (Arg2, 1))
                    {
                        UINI ()
                        Return (0)
                    }
                }
                Return (Buffer () { 0x00 })
            }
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

        //
        // Qualcomm SPMI PMIC Arbiter v2 Helpers (for PMI8950 Battery & USB Charger Status)
        // - Core channel table @ 0x0200F800 (256 x 32-bit entries, PPID = bits [19:8])
        // - Observer channels  @ 0x02C00000 + 0x8000 * Ch (read-only SPMI access)
        //
        Name (FGCH, 0xFFFF) // Cached SPMI channel for PMI8950 FG_SOC (SID=2, Periph=0x40 -> 0x240)
        Name (USCH, 0xFFFF) // Cached SPMI channel for PMI8950 USBCHGPTH (SID=2, Periph=0x13 -> 0x213)
        Name (OTCH, 0xFFFF) // Cached SPMI channel for PMI8950 SMBCHG_OTG (SID=2, Periph=0x11 -> 0x211)
        Name (BICH, 0xFFFF) // Cached SPMI channel for PMI8950 SMBCHG_BAT_IF (SID=2, Periph=0x12 -> 0x212)

        Method (SFTB, 1, Serialized)
        {
            OperationRegion (CTBL, SystemMemory, Add (0x0200F800, ShiftLeft (Arg0, 2)), 4)
            Field (CTBL, DWordAcc, NoLock, Preserve) { CVAL, 32 }
            Return (CVAL)
        }

        Method (SFND, 1, Serialized)
        {
            Store (0, Local0)
            While (LLess (Local0, 256))
            {
                Store (And (ShiftRight (SFTB (Local0), 8), 0xFFF), Local1)
                If (LEqual (Local1, Arg0))
                {
                    Return (Local0)
                }
                Increment (Local0)
            }
            Return (0xFFFF)
        }

        Method (SRD, 2, Serialized)
        {
            If (LGreaterEqual (Arg0, 256))
            {
                Return (0xFFFF)
            }
            OperationRegion (OBSV, SystemMemory, Add (0x02C00000, ShiftLeft (Arg0, 15)), 0x20)
            Field (OBSV, DWordAcc, NoLock, Preserve)
            {
                SCMD, 32,
                SCFG, 32,
                SSTS, 32,
                Offset (0x18),
                SDAT, 32
            }
            // SPMI_CMD_EXT_READL (1 << 27) | (RegOffset << 4)
            Store (Or (0x08000000, ShiftLeft (And (Arg1, 0xFF), 4)), SCMD)
            Store (0, Local0)
            While (LLess (Local0, 500))
            {
                Store (SSTS, Local1)
                If (And (Local1, 1))
                {
                    If (And (Local1, 0x0E))
                    {
                        Return (0xFFFF)
                    }
                    Return (And (SDAT, 0xFF))
                }
                Stall (5)
                Increment (Local0)
            }
            Return (0xFFFF)
        }

        Method (SWR, 3, Serialized)
        {
            If (LGreaterEqual (Arg0, 256))
            {
                Return (0)
            }
            OperationRegion (OWNR, SystemMemory, Add (0x02400000, ShiftLeft (Arg0, 15)), 0x20)
            Field (OWNR, DWordAcc, NoLock, Preserve)
            {
                WCMD, 32,
                WCFG, 32,
                WSTS, 32,
                Offset (0x10),
                WDAT, 32
            }
            Store (And (Arg2, 0xFF), WDAT)
            // SPMI_CMD_EXT_WRITEL (0 << 27) | (RegOffset << 4)
            Store (ShiftLeft (And (Arg1, 0xFF), 4), WCMD)
            Store (0, Local0)
            While (LLess (Local0, 500))
            {
                Store (WSTS, Local1)
                If (And (Local1, 1))
                {
                    If (And (Local1, 0x0E))
                    {
                        Return (0)
                    }
                    Return (1)
                }
                Stall (5)
                Increment (Local0)
            }
            Return (0)
        }

        // Returns 1 if USB OTG cable (RID_GND) is attached on PMI8950 SMBCHG_OTG (0x211 RT_STS bit 2)
        Method (OTGP, 0, Serialized)
        {
            If (LEqual (OTCH, 0xFFFF))
            {
                Store (SFND (0x211), OTCH)
            }
            If (LEqual (OTCH, 0xFFFF))
            {
                Return (0)
            }
            Store (SRD (OTCH, 0x10), Local0)
            If (LEqual (Local0, 0xFFFF))
            {
                Return (0)
            }
            If (And (Local0, 0x04))
            {
                Return (1)
            }
            Return (0)
        }

        // Automatically sync PMI8950 5V OTG VBUS boost (SMBCHG_BAT_IF 0x212 CMD_CHG_REG 0x42 bit 0)
        Method (OTGC, 0, Serialized)
        {
            If (LEqual (OTCH, 0xFFFF))
            {
                Store (SFND (0x211), OTCH)
            }
            If (LEqual (BICH, 0xFFFF))
            {
                Store (SFND (0x212), BICH)
            }
            If (LOr (LEqual (OTCH, 0xFFFF), LEqual (BICH, 0xFFFF)))
            {
                Return (0)
            }
            Store (OTGP (), Local0)
            Store (SRD (BICH, 0x42), Local1)
            If (LEqual (Local1, 0xFFFF))
            {
                Return (0)
            }
            If (LEqual (Local0, 1))
            {
                SWR (OTCH, 0xD0, 0xA5)
                SWR (OTCH, 0xF1, 0x48)
                If (LEqual (And (Local1, 0x01), 0))
                {
                    SWR (BICH, 0x42, Or (Local1, 0x01))
                }
            }
            Else
            {
                If (And (Local1, 0x01))
                {
                    SWR (BICH, 0x42, And (Local1, 0xFE))
                }
            }
            Return (Local0)
        }

        // Returns 1 if USB charger 5V is present on PMI8950 USBCHGPTH (RT_STS 0x10: !UV && !OV && !OTG)
        Method (USBP, 0, Serialized)
        {
            If (LEqual (OTGP (), 1))
            {
                Return (0)
            }
            If (LEqual (USCH, 0xFFFF))
            {
                Store (SFND (0x213), USCH)
            }
            If (LEqual (USCH, 0xFFFF))
            {
                Return (0)
            }
            Store (SRD (USCH, 0x10), Local0)
            If (LEqual (Local0, 0xFFFF))
            {
                Return (0)
            }
            If (LEqual (And (Local0, 0x03), 0))
            {
                Return (1)
            }
            Return (0)
        }

        // AC / USB Charger Adapter (Native Windows CmBatt / AcpiAC)
        Device (ADP1)
        {
            Name (_HID, "ACPI0003")
            Name (_UID, 0)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
            Method (_PSR, 0, NotSerialized) { Return (\_SB.USBP ()) }
            Method (_PCL, 0, NotSerialized) { Return (Package () { \_SB }) }
        }

        // Control Method Battery (PMI8950 Fuel Gauge FG_SOC @ 0x4009, 4000 mAh / 15400 mWh)
        Device (BAT0)
        {
            Name (_HID, EisaId ("PNP0C0A"))
            Name (_UID, 0)

            Name (PBST, Package (4)
            {
                0x00000001, // State: Discharging
                0xFFFFFFFF, // Rate: Unknown
                15400,      // Remaining Capacity (mWh)
                3850        // Present Voltage (mV)
            })

            Method (_STA, 0, NotSerialized) { Return (0x1F) }

            Method (_BIF, 0, NotSerialized)
            {
                Return (Package (13)
                {
                    0,          // Power Unit: mWh
                    15400,      // Design Capacity (4000 mAh * 3.85V)
                    15400,      // Last Full Charge Capacity
                    1,          // Rechargeable
                    3850,       // Design Voltage (mV)
                    1540,       // Warning Capacity (10%)
                    770,        // Low Capacity (5%)
                    154,        // Granularity 1 (1%)
                    154,        // Granularity 2 (1%)
                    "BN43",     // Model
                    "0001",     // Serial
                    "LiP",      // Type
                    "Xiaomi"    // OEM
                })
            }

            Method (_BST, 0, Serialized)
            {
                \_SB.OTGC ()

                If (LEqual (\_SB.FGCH, 0xFFFF))
                {
                    Store (\_SB.SFND (0x240), \_SB.FGCH)
                }

                // Read FG_SOC_MONOTONIC_SOC (0x4009): 0..255 -> 0..100%
                Store (\_SB.SRD (\_SB.FGCH, 0x09), Local0)
                If (LEqual (Local0, 0xFFFF))
                {
                    Store (15400, Local1) // Fallback 100% on read error
                    Store (255, Local0)
                }
                Else
                {
                    // Avoid accidental 0% critical-battery forced shutdown on glitch
                    If (LLess (Local0, 3))
                    {
                        Store (3, Local0)
                    }
                    Divide (Add (Multiply (Local0, 15400), 127), 255, Local2, Local1)
                }

                // Determine Charging (2) / Full (0) / Discharging (1)
                Store (\_SB.USBP (), Local3)
                If (LEqual (Local3, 1))
                {
                    If (LGreaterEqual (Local0, 254))
                    {
                        Store (0, Index (PBST, 0)) // Full / Idle on AC
                    }
                    Else
                    {
                        Store (2, Index (PBST, 0)) // Charging
                    }
                }
                Else
                {
                    Store (1, Index (PBST, 0)) // Discharging
                }

                Store (0xFFFFFFFF, Index (PBST, 1))
                Store (Local1, Index (PBST, 2))
                Store (3850, Index (PBST, 3))
                Return (PBST)
            }
        }

        // Qualcomm MDSS / Adreno 505 Display Controller (WDDM 2.2 + PMI8950 WLED Backlight)
        // - Memory[0]: MDSS / MDP5 registers (0x01A00000, 0xA0000)
        // - Memory[1]: SPMI PMIC Arbiter v2 Channels (0x02400000, 0x800000)
        // - Interrupt[0]: Adreno 505 KGSL-3D0 GIC_SPI 33 -> GSIV 65 (required by WDDM 2.2 dxgkrnl)
        Device (GPU0)
        {
            Name (_HID, "SANT0505")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x01A00000, 0x000A0000)
                Memory32Fixed (ReadWrite, 0x02400000, 0x00800000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Shared, ,, ) { 65 }
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Qualcomm WCN3620 / Pronto Bluetooth HCI-over-SMD Controller (BthX Lower Filter)
        // - Memory[0]: SMEM shared memory (0x86300000, 0x100000) -> APPS_RIVA_BT_CMD / BT_ACL
        // - Memory[1]: APCS IPC doorbell (0x0B011000, 0x1000) -> +0x08 BIT17 (WCNSS SMD)
        Device (BTH0)
        {
            Name (_HID, "SANT3620")
            Name (_UID, 0)
            Name (_CCA, 0)

            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0x86300000, 0x00100000)
                Memory32Fixed (ReadWrite, 0x0B011000, 0x00001000)
            })

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }

        // Qualcomm WCN3620 / Pronto v3 Wi-Fi Controller (WLAN_CTRL SMD + DXE DMA)
        // Maps SMEM/APCS_IPC/DXE/CCU directly in driver to avoid _CRS overlap with BTH0
        Device (WFN0)
        {
            Name (_HID, "SANT3621")
            Name (_UID, 0)
            Name (_CCA, 0)

            Method (_STA, 0, NotSerialized) { Return (0x0F) }
        }
    }
}
