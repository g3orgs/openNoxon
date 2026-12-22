.section .rodata.wlan_firmware, "a", %progbits
.balign 4
.global nx_wlan_ucode_start, nx_wlan_ucode_end
nx_wlan_ucode_start:
.incbin NX_WLAN_UCODE
nx_wlan_ucode_end:
.balign 4
.global nx_wlan_base_start, nx_wlan_base_end
nx_wlan_base_start:
.incbin NX_WLAN_BASE
nx_wlan_base_end:
.balign 4
.global nx_wlan_band_start, nx_wlan_band_end
nx_wlan_band_start:
.incbin NX_WLAN_BAND
nx_wlan_band_end:
