/* IRQ1 (INT 09h) keyboard handler for the DOS platform layer. Not part of kek: this
   file is meant to be copied and changed the same way demo/platform/ itself
   is (see main_sdl.c's own comment). */
#include "platform_dos_keyboard.h"

#include <dpmi.h>
#include <go32.h>
#include <pc.h>

#define DOS_KB_QUEUE_SIZE 64

typedef struct DOS_KeyEvent {
    uint16_t scancode;
    uint8_t down;
} DOS_KeyEvent;

/* Everything the interrupt handler touches, so dos_keyboard_install() knows
   exactly what to lock: a page fault while servicing INT 09h is a hang, not a
   recoverable error. */
static volatile DOS_KeyEvent dos_kb_queue_[DOS_KB_QUEUE_SIZE];
static volatile unsigned dos_kb_head_ = 0;
static volatile unsigned dos_kb_tail_ = 0;
static volatile int dos_kb_extended_ = 0;
static volatile int dos_kb_escape_down_ = 0;

static _go32_dpmi_seginfo dos_kb_old_handler_;
static _go32_dpmi_seginfo dos_kb_new_handler_;
static int dos_kb_installed_ = 0;

/* AT scancode set 1, make code (bit 7, the break flag, is masked off before
   indexing): the whole main block, so a key a scene starts using works here
   as it does under SDL. Codes with no KEK_scancode stay KEK_SCANCODE_UNKNOWN
   and are dropped. The numpad's own codes (0x47..0x53 without the 0xE0
   prefix) are the KP_ keys. */
static const uint16_t DOS_SCANCODE_TO_KEK_[128] = {
    [0x01] = KEK_SCANCODE_ESCAPE,
    [0x02] = KEK_SCANCODE_1, [0x03] = KEK_SCANCODE_2, [0x04] = KEK_SCANCODE_3, [0x05] = KEK_SCANCODE_4,
    [0x06] = KEK_SCANCODE_5, [0x07] = KEK_SCANCODE_6, [0x08] = KEK_SCANCODE_7, [0x09] = KEK_SCANCODE_8,
    [0x0A] = KEK_SCANCODE_9, [0x0B] = KEK_SCANCODE_0, [0x0C] = KEK_SCANCODE_MINUS, [0x0D] = KEK_SCANCODE_EQUALS,
    [0x0E] = KEK_SCANCODE_BACKSPACE, [0x0F] = KEK_SCANCODE_TAB,
    [0x10] = KEK_SCANCODE_Q, [0x11] = KEK_SCANCODE_W, [0x12] = KEK_SCANCODE_E, [0x13] = KEK_SCANCODE_R,
    [0x14] = KEK_SCANCODE_T, [0x15] = KEK_SCANCODE_Y, [0x16] = KEK_SCANCODE_U, [0x17] = KEK_SCANCODE_I,
    [0x18] = KEK_SCANCODE_O, [0x19] = KEK_SCANCODE_P, [0x1A] = KEK_SCANCODE_LEFTBRACKET,
    [0x1B] = KEK_SCANCODE_RIGHTBRACKET, [0x1C] = KEK_SCANCODE_RETURN, [0x1D] = KEK_SCANCODE_LCTRL,
    [0x1E] = KEK_SCANCODE_A, [0x1F] = KEK_SCANCODE_S, [0x20] = KEK_SCANCODE_D, [0x21] = KEK_SCANCODE_F,
    [0x22] = KEK_SCANCODE_G, [0x23] = KEK_SCANCODE_H, [0x24] = KEK_SCANCODE_J, [0x25] = KEK_SCANCODE_K,
    [0x26] = KEK_SCANCODE_L, [0x27] = KEK_SCANCODE_SEMICOLON, [0x28] = KEK_SCANCODE_APOSTROPHE,
    [0x29] = KEK_SCANCODE_GRAVE, [0x2A] = KEK_SCANCODE_LSHIFT, [0x2B] = KEK_SCANCODE_BACKSLASH,
    [0x2C] = KEK_SCANCODE_Z, [0x2D] = KEK_SCANCODE_X, [0x2E] = KEK_SCANCODE_C, [0x2F] = KEK_SCANCODE_V,
    [0x30] = KEK_SCANCODE_B, [0x31] = KEK_SCANCODE_N, [0x32] = KEK_SCANCODE_M, [0x33] = KEK_SCANCODE_COMMA,
    [0x34] = KEK_SCANCODE_PERIOD, [0x35] = KEK_SCANCODE_SLASH, [0x36] = KEK_SCANCODE_RSHIFT,
    [0x37] = KEK_SCANCODE_KP_MULTIPLY, [0x38] = KEK_SCANCODE_LALT, [0x39] = KEK_SCANCODE_SPACE,
    [0x3A] = KEK_SCANCODE_CAPSLOCK,
    [0x3B] = KEK_SCANCODE_F1, [0x3C] = KEK_SCANCODE_F2, [0x3D] = KEK_SCANCODE_F3, [0x3E] = KEK_SCANCODE_F4,
    [0x3F] = KEK_SCANCODE_F5, [0x40] = KEK_SCANCODE_F6, [0x41] = KEK_SCANCODE_F7, [0x42] = KEK_SCANCODE_F8,
    [0x43] = KEK_SCANCODE_F9, [0x44] = KEK_SCANCODE_F10,
    [0x45] = KEK_SCANCODE_NUMLOCK, [0x46] = KEK_SCANCODE_SCROLLLOCK,
    [0x47] = KEK_SCANCODE_KP_7, [0x48] = KEK_SCANCODE_KP_8, [0x49] = KEK_SCANCODE_KP_9,
    [0x4A] = KEK_SCANCODE_KP_MINUS, [0x4B] = KEK_SCANCODE_KP_4, [0x4C] = KEK_SCANCODE_KP_5,
    [0x4D] = KEK_SCANCODE_KP_6, [0x4E] = KEK_SCANCODE_KP_PLUS, [0x4F] = KEK_SCANCODE_KP_1,
    [0x50] = KEK_SCANCODE_KP_2, [0x51] = KEK_SCANCODE_KP_3, [0x52] = KEK_SCANCODE_KP_0,
    [0x53] = KEK_SCANCODE_KP_PERIOD, [0x56] = KEK_SCANCODE_NONUSBACKSLASH,
    [0x57] = KEK_SCANCODE_F11, [0x58] = KEK_SCANCODE_F12,
};

/* The 0xE0-prefixed extended set: the grey keys beside the numpad and the
   right-hand modifiers, matching set 1's actual codes. */
static const uint16_t DOS_SCANCODE_EXT_TO_KEK_[128] = {
    [0x1C] = KEK_SCANCODE_KP_ENTER, [0x1D] = KEK_SCANCODE_RCTRL, [0x35] = KEK_SCANCODE_KP_DIVIDE,
    [0x38] = KEK_SCANCODE_RALT,
    [0x47] = KEK_SCANCODE_HOME, [0x48] = KEK_SCANCODE_UP, [0x49] = KEK_SCANCODE_PAGEUP,
    [0x4B] = KEK_SCANCODE_LEFT, [0x4D] = KEK_SCANCODE_RIGHT, [0x4F] = KEK_SCANCODE_END,
    [0x50] = KEK_SCANCODE_DOWN, [0x51] = KEK_SCANCODE_PAGEDOWN, [0x52] = KEK_SCANCODE_INSERT,
    [0x53] = KEK_SCANCODE_DELETE,
};

static void dos_kb_push_(uint16_t scancode, uint8_t down) {
    unsigned next = (dos_kb_head_ + 1u) % DOS_KB_QUEUE_SIZE;

    if (next == dos_kb_tail_) {
        return; /* full: drop rather than block waiting for the main loop */
    }
    dos_kb_queue_[dos_kb_head_].scancode = scancode;
    dos_kb_queue_[dos_kb_head_].down = down;
    dos_kb_head_ = next;
}

/* The IRET wrapper supplies the interrupt stack and saves registers. Consume
   the scancode here rather than chaining to BIOS: otherwise BIOS also queues
   game keys, which DOS reads as prompt input after the demo exits. */
static void dos_kb_handler_(void) {
    unsigned char code = inportb(0x60);
    unsigned char control = inportb(0x61);
    uint16_t kc;

    outportb(0x61, control | 0x80u);
    outportb(0x61, control);
    outportb(0x20, 0x20); /* acknowledge IRQ1 even for prefix/unknown bytes */

    if (code == 0xE0) {
        dos_kb_extended_ = 1;
        return;
    }

    kc = dos_kb_extended_ ? DOS_SCANCODE_EXT_TO_KEK_[code & 0x7Fu]
                          : DOS_SCANCODE_TO_KEK_[code & 0x7Fu];
    dos_kb_extended_ = 0;
    if (kc == KEK_SCANCODE_ESCAPE) {
        dos_kb_escape_down_ = (code & 0x80u) == 0;
    }
    if (kc != KEK_SCANCODE_UNKNOWN) {
        dos_kb_push_(kc, (uint8_t)((code & 0x80u) == 0));
    }
}

int dos_keyboard_install(void) {
    /* A function pointer has no portable conversion to void*; a union is the
       usual way to hand one to an API that (like this one) wants an address
       rather than a call, without a -Wpedantic complaint at the cast. */
    union { void (*fn)(void); void* obj; } handler_addr;

    if (dos_kb_installed_) {
        return 1;
    }
    dos_kb_head_ = 0;
    dos_kb_tail_ = 0;
    dos_kb_extended_ = 0;
    dos_kb_escape_down_ = 0;

    _go32_dpmi_lock_data((void*)dos_kb_queue_, sizeof(dos_kb_queue_));
    _go32_dpmi_lock_data((void*)&dos_kb_head_, sizeof(dos_kb_head_));
    _go32_dpmi_lock_data((void*)&dos_kb_tail_, sizeof(dos_kb_tail_));
    _go32_dpmi_lock_data((void*)&dos_kb_extended_, sizeof(dos_kb_extended_));
    _go32_dpmi_lock_data((void*)&dos_kb_escape_down_, sizeof(dos_kb_escape_down_));
    _go32_dpmi_lock_data((void*)DOS_SCANCODE_TO_KEK_, sizeof(DOS_SCANCODE_TO_KEK_));
    _go32_dpmi_lock_data((void*)DOS_SCANCODE_EXT_TO_KEK_, sizeof(DOS_SCANCODE_EXT_TO_KEK_));
    /* The handler compiles to well under this; a fixed generous size is the
       usual way to lock a short ISR without a linker section to size it by. */
    handler_addr.fn = dos_kb_handler_;
    _go32_dpmi_lock_code(handler_addr.obj, 4096);

    dos_kb_new_handler_.pm_offset = (int)dos_kb_handler_;
    dos_kb_new_handler_.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&dos_kb_new_handler_) != 0) {
        return 0;
    }
    if (_go32_dpmi_get_protected_mode_interrupt_vector(9, &dos_kb_old_handler_) != 0) {
        _go32_dpmi_free_iret_wrapper(&dos_kb_new_handler_);
        return 0;
    }
    if (_go32_dpmi_set_protected_mode_interrupt_vector(9, &dos_kb_new_handler_) != 0) {
        _go32_dpmi_free_iret_wrapper(&dos_kb_new_handler_);
        return 0;
    }
    dos_kb_installed_ = 1;
    return 1;
}

void dos_keyboard_remove(void) {
    if (!dos_kb_installed_) {
        return;
    }
    _go32_dpmi_set_protected_mode_interrupt_vector(9, &dos_kb_old_handler_);
    _go32_dpmi_free_iret_wrapper(&dos_kb_new_handler_);
    dos_kb_installed_ = 0;
}

void dos_keyboard_wait_for_escape_release(void) {
    while (dos_kb_escape_down_) {
        /* IRQ1 updates the flag even if the event queue is full. */
    }
}

void dos_keyboard_pump(KEK_engine* engine) {
    while (dos_kb_tail_ != dos_kb_head_) {
        DOS_KeyEvent ev = dos_kb_queue_[dos_kb_tail_];
        dos_kb_tail_ = (dos_kb_tail_ + 1u) % DOS_KB_QUEUE_SIZE;
        if (ev.down) {
            kek_key_down(engine, ev.scancode);
        } else {
            kek_key_up(engine, ev.scancode);
        }
    }
}
