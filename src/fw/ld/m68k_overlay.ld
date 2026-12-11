    /* frank-amiga (from pico-amiga's src/pico/ld/section_extra_post_data.incl):
     * Musashi's hot handler sets - the 68000's (tools/musashi/musashi_hot.txt,
     * gen/m68kops.c) and the 68EC020's (musashi_hot_020.txt, gen/m68kops_020.c)
     * - are two sections at ONE SRAM address, as ld's OVERLAY lays them out:
     * their load images sit in flash, crt0 does not copy them,
     * board_load_cpu_overlay() copies the running CPU's set in at amiga_set_cpu().
     * Only one CPU runs at a time, so the window costs the larger set. Put by
     * CMakeLists.txt between .bss and .heap of frank-sdk's memmap_frank.ld. */
    m68k_ovl_000 : {
        . = ALIGN(4);
        __m68k_ovl_start = .;
        *(m68k_ovl_000*)
        . = ALIGN(4);
    } > RAM AT> FLASH
    m68k_ovl_020 ADDR(m68k_ovl_000) : {
        *(m68k_ovl_020*)
        . = ALIGN(4);
    } > RAM AT> FLASH
    /* The region's counter would stand at the end of the LAST section, the
     * smaller set's: this 4-byte section moves it to the window's end, where
     * .heap starts. */
    .m68k_ovl_end ADDR(m68k_ovl_000) + MAX(SIZEOF(m68k_ovl_000), SIZEOF(m68k_ovl_020)) (NOLOAD) : {
        . = ALIGN(4);
        . += 4;
        __m68k_ovl_end = .;
    } > RAM
    __load_start_m68k_ovl_000 = LOADADDR(m68k_ovl_000);
    __load_stop_m68k_ovl_000  = LOADADDR(m68k_ovl_000) + SIZEOF(m68k_ovl_000);
    __load_start_m68k_ovl_020 = LOADADDR(m68k_ovl_020);
    __load_stop_m68k_ovl_020  = LOADADDR(m68k_ovl_020) + SIZEOF(m68k_ovl_020);
