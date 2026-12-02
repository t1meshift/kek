/* MBR for make_hdd.sh's images: the HDD carries no OS, so a BIOS that boots
   C: first lands here and is sent on to the floppy (A:), which boots FreeDOS
   and runs C:\AUTORUN.BAT. Relocates itself to 0x600 so the floppy's boot
   sector can be read to 0x7C00; after four failed reads, INT 18h hands the
   BIOS the next boot device. Only the code bytes are written into the
   image: the partition table and the 55AA signature stay as sfdisk left
   them. Build: as --32 + ld -Ttext 0 + objcopy -O binary -j .text. */
        .code16
        .text
        .globl _start
_start:
        cli
        xorw    %ax, %ax
        movw    %ax, %ds
        movw    %ax, %es
        movw    %ax, %ss
        movw    $0x7c00, %sp
        sti
        movw    $0x7c00, %si
        movw    $0x0600, %di
        movw    $256, %cx
        cld
        rep movsw
        ljmp    $0, $(0x600 + reloc - _start)
reloc:
        movw    $4, %bp
retry:
        xorw    %ax, %ax
        xorw    %dx, %dx
        int     $0x13
        movw    $0x0201, %ax
        movw    $0x7c00, %bx
        movw    $0x0001, %cx
        xorw    %dx, %dx
        int     $0x13
        jnc     ok
        decw    %bp
        jnz     retry
        int     $0x18
ok:
        xorw    %dx, %dx
        ljmp    $0, $0x7c00
