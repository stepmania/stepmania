// Virtual game controller for testing on a rooted emulator.
// Creates a uinput device, then reads commands from stdin:
//   press <btn> | release <btn> | tap <btn> | axis <name> <value> | sleep <ms> | quit
// Buttons: A B X Y TL TR SELECT START MODE THUMBL THUMBR, or B1..B12 (BTN_TRIGGER..)
// Axes: X Y Z RX RY RZ HAT0X HAT0Y
// Usage: vpad [xbox|dancepad]
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fd;

static void emit(int type, int code, int val) {
    struct input_event ie;
    memset(&ie, 0, sizeof(ie));
    ie.type = type; ie.code = code; ie.value = val;
    write(fd, &ie, sizeof(ie));
}
static void sync_ev(void) { emit(EV_SYN, SYN_REPORT, 0); }

struct named { const char *name; int code; };
static const struct named buttons[] = {
    {"A", BTN_A}, {"B", BTN_B}, {"X", BTN_X}, {"Y", BTN_Y}, {"TL", BTN_TL}, {"TR", BTN_TR},
    {"SELECT", BTN_SELECT}, {"START", BTN_START}, {"MODE", BTN_MODE},
    {"THUMBL", BTN_THUMBL}, {"THUMBR", BTN_THUMBR},
    {"B1", BTN_TRIGGER}, {"B2", BTN_THUMB}, {"B3", BTN_THUMB2}, {"B4", BTN_TOP},
    {"B5", BTN_TOP2}, {"B6", BTN_PINKIE}, {"B7", BTN_BASE}, {"B8", BTN_BASE2},
    {"B9", BTN_BASE3}, {"B10", BTN_BASE4}, {"B11", BTN_BASE5}, {"B12", BTN_BASE6},
    {0, 0}};
static const struct named axes[] = {
    {"X", ABS_X}, {"Y", ABS_Y}, {"Z", ABS_Z}, {"RX", ABS_RX}, {"RY", ABS_RY}, {"RZ", ABS_RZ},
    {"HAT0X", ABS_HAT0X}, {"HAT0Y", ABS_HAT0Y}, {0, 0}};

static int lookup(const struct named *t, const char *n) {
    for (; t->name; ++t) if (!strcmp(t->name, n)) return t->code;
    return -1;
}

static void setup_abs(int code, int min, int max) {
    struct uinput_abs_setup a;
    memset(&a, 0, sizeof(a));
    a.code = code; a.absinfo.minimum = min; a.absinfo.maximum = max;
    ioctl(fd, UI_SET_ABSBIT, code);
    ioctl(fd, UI_ABS_SETUP, &a);
}

int main(int argc, char **argv) {
    int dancepad = argc > 1 && !strcmp(argv[1], "dancepad");
    fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) { perror("open /dev/uinput"); return 1; }

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_USB;
    if (dancepad) {
        // A generic USB HID joystick, like most dance pad adapters.
        for (int c = BTN_TRIGGER; c <= BTN_BASE6; ++c) ioctl(fd, UI_SET_KEYBIT, c);
        setup_abs(ABS_X, -127, 127);
        setup_abs(ABS_Y, -127, 127);
        us.id.vendor = 0x1234; us.id.product = 0x5678;
        strcpy(us.name, "Test USB Dance Pad");
    } else {
        // Looks like an Xbox 360 pad, so Android applies its stock key layout.
        int btns[] = {BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR, BTN_SELECT, BTN_START,
                      BTN_MODE, BTN_THUMBL, BTN_THUMBR};
        for (unsigned i = 0; i < sizeof(btns) / sizeof(*btns); ++i) ioctl(fd, UI_SET_KEYBIT, btns[i]);
        setup_abs(ABS_X, -32768, 32767); setup_abs(ABS_Y, -32768, 32767);
        setup_abs(ABS_RX, -32768, 32767); setup_abs(ABS_RY, -32768, 32767);
        setup_abs(ABS_Z, 0, 255); setup_abs(ABS_RZ, 0, 255);
        setup_abs(ABS_HAT0X, -1, 1); setup_abs(ABS_HAT0Y, -1, 1);
        us.id.vendor = 0x045e; us.id.product = 0x028e; us.id.version = 0x114;
        strcpy(us.name, "Test Xbox 360 Controller");
    }
    ioctl(fd, UI_DEV_SETUP, &us);
    if (ioctl(fd, UI_DEV_CREATE) < 0) { perror("UI_DEV_CREATE"); return 1; }
    fprintf(stderr, "vpad: created %s\n", us.name);

    char line[256];
    while (fgets(line, sizeof(line), stdin)) {
        char cmd[32] = "", a1[32] = "";
        int v = 0;
        int n = sscanf(line, "%31s %31s %d", cmd, a1, &v);
        if (n < 1) continue;
        if (!strcmp(cmd, "quit")) break;
        if (!strcmp(cmd, "sleep")) { usleep(atoi(a1) * 1000); continue; }
        if (!strcmp(cmd, "axis")) {
            int c = lookup(axes, a1);
            if (c >= 0) { emit(EV_ABS, c, v); sync_ev(); }
            continue;
        }
        int c = lookup(buttons, a1);
        if (c < 0) { fprintf(stderr, "vpad: unknown %s\n", a1); continue; }
        if (!strcmp(cmd, "press") || !strcmp(cmd, "tap")) { emit(EV_KEY, c, 1); sync_ev(); }
        if (!strcmp(cmd, "tap")) usleep(80000);
        if (!strcmp(cmd, "release") || !strcmp(cmd, "tap")) { emit(EV_KEY, c, 0); sync_ev(); }
    }
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
    return 0;
}
