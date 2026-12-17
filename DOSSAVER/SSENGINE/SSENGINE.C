/* SSENGINE.COM - screensaver engine TSR (Turbo C 3.0, tiny model).

   After a time with no key or mouse activity it runs a screensaver EXE
   (BUBBLES.EXE / MATRIX.EXE, next to SSENGINE.COM), at the DOS prompt or
   inside a text-mode program:
     - only at a safe point: timer tick with InDOS = 0, or DOS idle
       (INT 28h) with DOS's swappable data area saved around it; never
       inside a video or disk BIOS call, under Windows, or in graphics;
     - the memory above SSENGINE (the running program, its environment,
       COMMAND's transient part) is copied to XMS, one free block is put
       in its place and the saver is started there (INT 21h 4B00h);
     - vectors pointing into that memory are pointed back to the table as
       it was at install while the saver runs;
     - afterwards memory, interrupt table, text screen, font, VGA
       registers and palette, mouse driver state and DOS state are put
       back, and the program continues as if nothing happened.
   Patterns from ESPTSR (VSTREAM\ESPTSR): safe points, video BIOS depth
   stub, own stack. Load it LOW and LAST in AUTOEXEC (needs HIMEM/XMS).

   SSENGINE           main screen      SSENGINE /LOAD install, /U unload
   SSENGINE /NOW      start the saver now
   SSENGINE /WAIT:n   install, wait n seconds (testing)
   INT 2Fh AX=D7E0h BX=5353h, CX: 0 check (AX=FFFFh, BX=segment),
   1 set config (DL saver, DH wait index, SI bit0 in programs, bit1
   mouse), 2 start now, 3 status (AX: bit0 busy, bit1 pending, bit2
   Windows). */
#include <alloc.h>
#include <dos.h>
#include <dir.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char Byte;
typedef void interrupt (*Vector)();
#define SET_VECTOR(n, h) setvect(n, (Vector)MK_FP(_CS, FP_OFF(h)))
#define API_AX 0xD7E0
#define API_BX 0x5353
#define TICKS_PER_MIN 1092UL

/* ---- Resident data ---------------------------------------------------- */
static Byte resident;
static Byte cfgSaver = 4, cfgWait = 3, cfgInPrograms = 1, cfgMouse = 1;
static const unsigned waitMinutes[9] = { 1, 2, 3, 5, 10, 15, 20, 30, 60 };
static unsigned long idleTicks, limitTicks = 5 * TICKS_PER_MIN;
static volatile Byte pending, busy, winActive;
static Byte randomTurn, lastResult;
static char saverDir[80], saverPath[96];
static const char *const saverFiles[4] = { "BUBBLES.EXE", "MATRIX.EXE", "FIREWORK.EXE", "CLRCIRCL.EXE" };

static Vector oldTimer, oldKbd, oldIdle, oldMux, oldVideo, oldDisk;
static Byte far *inDosPtr, far *critErrPtr;
static Byte far *sdaPtr;
static unsigned sdaSize;
static Byte sdaBuf[2048];
static unsigned videoDepth, diskDepth;
static unsigned far *curPspPtr;
static unsigned shellPsp, regionStart;
static void far *xmsEntry;
static unsigned xmsHandle;
static unsigned long xmsVideoOff;
static void far *installIvt[256], far *savedIvt[256];
static Byte vstate[2048];
static Byte mouseState[1024];
static unsigned mouseStateSize;
static Byte mouseSaved;
static Byte stack[3072];
static unsigned stackTop, savedSS, savedSP;

/* INT 10h / 13h wrappers: count how deep we are in the BIOS (ESPTSR's
   stub, without its pre-hook): inc cs:[depth]; pushf; call far cs:[old];
   pushf; dec cs:[depth]; result flags with the caller's IF; retf 2. */
static Byte stub10[41] = {
    0x2E, 0xFF, 0x06, 0, 0,  0x9C, 0x2E, 0xFF, 0x1E, 0, 0,  0x9C,
    0x2E, 0xFF, 0x0E, 0, 0,  0x55, 0x89, 0xE5,  0x81, 0x66, 0x02, 0xFF, 0xFD,
    0xF6, 0x46, 0x09, 0x02,  0x74, 0x05,  0x81, 0x4E, 0x02, 0x00, 0x02,
    0x5D, 0x9D,  0xCA, 0x02, 0x00 };
static Byte stub13[41], stub33[41];
/* Mouse activity: the driver is asked for position and buttons every
   other tick (when no program is inside INT 33h). Its IRQ isn't used:
   on a shared line (a serial port) it fires without any mouse move. */
static Vector oldMouseApi;
static unsigned mouseDepth, lastMouseX, lastMouseY, lastMouseB;
static Byte mousePoll, mousePhase, mouseChanged;
static unsigned mouseAtX, mouseAtY;

static void patchStub(Byte *stub, unsigned depth, unsigned old)
{
    stub[3] = (Byte)depth; stub[4] = (Byte)(depth >> 8);
    stub[9] = (Byte)old;   stub[10] = (Byte)(old >> 8);
    stub[15] = (Byte)depth; stub[16] = (Byte)(depth >> 8);
}

/* ---- XMS --------------------------------------------------------------- */
static struct {
    unsigned long length;
    unsigned srcHandle;
    unsigned long srcOffset;
    unsigned dstHandle;
    unsigned long dstOffset;
} xmove;

static int xmsCall(void)          /* AH = 0Bh move, DS:SI = xmove */
{
    asm push si
    asm mov ah, 0x0B
    asm lea si, xmove
    asm call dword ptr xmsEntry
    asm pop si
    return _AX;
}

/* Copies n bytes (even) between conventional seg:0 and XMS offset. */
static int toXms(unsigned seg, unsigned long n, unsigned long off)
{
    xmove.length = n; xmove.srcHandle = 0;
    xmove.srcOffset = (unsigned long)seg << 16;
    xmove.dstHandle = xmsHandle; xmove.dstOffset = off;
    return xmsCall() == 1;
}

static int fromXms(unsigned seg, unsigned long n, unsigned long off)
{
    xmove.length = n; xmove.srcHandle = xmsHandle; xmove.srcOffset = off;
    xmove.dstHandle = 0; xmove.dstOffset = (unsigned long)seg << 16;
    return xmsCall() == 1;
}

/* ---- Video ------------------------------------------------------------- */
static Byte vMode, vStateOk;
static unsigned vVbe;
static union REGS r;
static struct SREGS sr;

static int textMode(void)
{
    Byte m = *(Byte far *)MK_FP(0x40, 0x49);
    return m <= 3 || m == 7 || m == 0x24 || (m >= 0x50 && m <= 0x5A);
}

/* VGA set up to read or write font plane 2 at A000:0000. */
static void planeTwo(void)
{
    outport(0x3C4, 0x0100);
    outport(0x3C4, 0x0402);              /* map mask: plane 2 */
    outport(0x3C4, 0x0704);              /* sequential, extended memory */
    outport(0x3C4, 0x0300);
    outport(0x3CE, 0x0204);              /* read map 2 */
    outport(0x3CE, 0x0005);
    outport(0x3CE, 0x0406);              /* A000, 64 KB, alphanumeric */
}

static void textRegisters(void)          /* back to normal text access */
{
    outport(0x3C4, 0x0100);
    outport(0x3C4, 0x0302);
    outport(0x3C4, 0x0304);
    outport(0x3C4, 0x0300);
    outport(0x3CE, 0x0004);
    outport(0x3CE, 0x1005);
    outport(0x3CE, 0x0E06);
}

static void saveVideo(void)
{
    r.x.ax = 0x0F00; int86(0x10, &r, &r);
    vMode = r.h.al & 0x7F;
    vVbe = 0;
    r.x.ax = 0x4F03; int86(0x10, &r, &r);
    if (r.x.ax == 0x004F && r.x.bx >= 0x100) vVbe = r.x.bx & 0x7FFF;
    vStateOk = 0;
    r.x.ax = 0x1C00; r.x.cx = 7; int86(0x10, &r, &r);
    if (r.h.al == 0x1C && r.x.bx && r.x.bx * 64U <= sizeof(vstate)) {
        segread(&sr);
        r.x.ax = 0x1C01; r.x.cx = 7; r.x.bx = (unsigned)vstate;
        sr.es = _DS;
        int86x(0x10, &r, &r, &sr);
        vStateOk = 1;
    }
    toXms(0xB800, 32768UL, xmsVideoOff);              /* text pages */
    planeTwo();
    toXms(0xA000, 32768UL, xmsVideoOff + 32768UL);    /* fonts */
    textRegisters();
}

static void restoreVideo(void)
{
    if (vVbe) { r.x.ax = 0x4F02; r.x.bx = vVbe | 0x8000; }
    else r.x.ax = vMode | 0x80;                       /* don't clear */
    int86(0x10, &r, &r);
    planeTwo();
    fromXms(0xA000, 32768UL, xmsVideoOff + 32768UL);
    textRegisters();
    if (vStateOk) {                    /* registers, BIOS data, palette */
        segread(&sr);
        r.x.ax = 0x1C02; r.x.cx = 7; r.x.bx = (unsigned)vstate;
        sr.es = _DS;
        int86x(0x10, &r, &r, &sr);
    }
    fromXms(0xB800, 32768UL, xmsVideoOff);
}

/* ---- Running the saver ---------------------------------------------- */
static struct {
    unsigned env;
    unsigned tailOff, tailSeg;
    unsigned fcb1Off, fcb1Seg, fcb2Off, fcb2Seg;
} execBlock;
static Byte emptyTail[2] = { 0, 0x0D }, emptyFcb[16];
static unsigned execSS, execSP, execFailed;

#pragma argsused
static void interrupt critHandler(unsigned bp, unsigned di, unsigned si,
                                  unsigned ds, unsigned es, unsigned dx,
                                  unsigned cx, unsigned bx, unsigned ax)
{
    ax = (ax & 0xFF00) | 3;           /* fail the call */
}
static void interrupt breakHandler(void) { }

static int doExec(void)
{
    execBlock.env = 0;
    execBlock.tailOff = (unsigned)emptyTail; execBlock.tailSeg = _DS;
    execBlock.fcb1Off = execBlock.fcb2Off = (unsigned)emptyFcb;
    execBlock.fcb1Seg = execBlock.fcb2Seg = _DS;
    asm push bp
    asm push si
    asm push di
    asm push ds
    asm push es
    asm mov word ptr cs:execSS, ss
    asm mov word ptr cs:execSP, sp
    asm mov ax, 0x4B00
    asm lea dx, saverPath
    asm push ds
    asm pop es
    asm lea bx, execBlock
    asm int 0x21
    asm sbb cx, cx
    asm cli
    asm mov ss, word ptr cs:execSS
    asm mov sp, word ptr cs:execSP
    asm sti
    asm pop es
    asm pop ds
    asm pop di
    asm pop si
    asm pop bp
    asm mov word ptr cs:execFailed, cx
    return !execFailed;
}

/* Memory above us: [regionStart, end). Returns 0 if the chain looks
   wrong. *type: 'Z' if it ends conventional memory, 'M' if it links on
   to upper memory (then end is the link MCB, kept). */
static unsigned regionEnd;
static Byte regionType;
static int findRegion(void)
{
    unsigned seg = regionStart, n = 0, next;
    for (;;) {
        Byte t = *(Byte far *)MK_FP(seg, 0);
        if (t != 'M' && t != 'Z') return 0;
        next = seg + *(unsigned far *)MK_FP(seg, 3) + 1;
        if (t == 'Z') { regionEnd = next; regionType = 'Z'; break; }
        if (next >= 0x9FFF) { regionEnd = next; regionType = 'M'; break; }
        seg = next;
        if (++n > 2000) return 0;
    }
    return regionEnd > regionStart + 0x100 && regionEnd <= 0xA000;
}

static void runSaver(void)
{
    unsigned i, oldPsp, oldDtaOff, oldDtaSeg, strategy, umbLink;
    unsigned long bytes;
    Byte breakState, picLo, picHi;
    void far *v23, far *v24;
    lastResult = 1;
    if (!findRegion()) return;
    bytes = (unsigned long)(regionEnd - regionStart) * 16;
    if (bytes > xmsVideoOff) return;
    lastResult = 2;
    /* Mouse driver state (only if it lives below the swapped memory). */
    mouseSaved = 0;
    if (mouseStateSize) {
        void far *m = *(void far * far *)MK_FP(0, 0x33 * 4);
        if (FP_SEG(m) < regionStart || FP_SEG(m) >= 0xA000) {
            segread(&sr);
            r.x.ax = 0x16; r.x.bx = mouseStateSize; r.x.dx = (unsigned)mouseState;
            sr.es = _DS;
            int86x(0x33, &r, &r, &sr);
            mouseSaved = 1;
        }
    }
    /* No mouse pointer over the saver: hidden now; afterwards the saved
       driver state (or one show call) brings it back only if it was shown. */
    if (mousePoll) {
        r.x.ax = 3; int86(0x33, &r, &r);
        mouseAtX = r.x.cx; mouseAtY = r.x.dx;
        r.x.ax = 2; int86(0x33, &r, &r);
    }
    saveVideo();
    if (!toXms(regionStart, bytes, 0)) {
        restoreVideo();
        if (mousePoll) { r.x.ax = 1; int86(0x33, &r, &r); }
        return;
    }
    picLo = inportb(0x21); picHi = inportb(0xA1);

    /* Interrupt table: vectors into the swapped memory go back to how
       they were at install. */
    disable();
    _fmemcpy((void far *)savedIvt, MK_FP(0, 0), 1024);
    for (i = 0; i < 256; ++i) {
        unsigned long a = ((unsigned long)FP_SEG(savedIvt[i]) << 4) + FP_OFF(savedIvt[i]);
        if (a >= (unsigned long)regionStart << 4 && a < (unsigned long)regionEnd << 4)
            *(void far * far *)MK_FP(0, i * 4) = installIvt[i];
    }
    v23 = *(void far * far *)MK_FP(0, 0x23 * 4);
    v24 = *(void far * far *)MK_FP(0, 0x24 * 4);
    *(void far * far *)MK_FP(0, 0x23 * 4) = MK_FP(_CS, FP_OFF(breakHandler));
    *(void far * far *)MK_FP(0, 0x24 * 4) = MK_FP(_CS, FP_OFF(critHandler));
    /* One free block over the swapped memory. */
    *(Byte far *)MK_FP(regionStart, 0) = regionType;
    *(unsigned far *)MK_FP(regionStart, 1) = 0;
    *(unsigned far *)MK_FP(regionStart, 3) = regionEnd - regionStart - 1;
    enable();

    /* DOS state: our PSP, our DTA, low memory first, no UMBs, no ^C. */
    r.h.ah = 0x51; intdos(&r, &r); oldPsp = r.x.bx;
    r.h.ah = 0x50; r.x.bx = _psp; intdos(&r, &r);
    r.h.ah = 0x2F; intdosx(&r, &r, &sr); oldDtaOff = r.x.bx; oldDtaSeg = sr.es;
    r.h.ah = 0x1A; r.x.dx = 0x80; intdos(&r, &r);
    r.x.ax = 0x5800; intdos(&r, &r); strategy = r.x.ax;
    r.x.ax = 0x5802; intdos(&r, &r); umbLink = r.h.al;
    r.x.ax = 0x5803; r.x.bx = 0; intdos(&r, &r);
    r.x.ax = 0x5801; r.x.bx = 0; intdos(&r, &r);
    r.x.ax = 0x3300; intdos(&r, &r); breakState = r.h.dl;
    r.x.ax = 0x3301; r.h.dl = 0; intdos(&r, &r);

    /* The saver: Bubbles, Matrix or each in turn. */
    strcpy(saverPath, saverDir);
    if (cfgSaver == 4) randomTurn = (Byte)((randomTurn + 1) & 3);
    strcat(saverPath, saverFiles[cfgSaver == 4 ? randomTurn : cfgSaver]);
    lastResult = doExec() ? 0 : 3;

    r.x.ax = 0x3301; r.h.dl = breakState; intdos(&r, &r);
    r.x.ax = 0x5801; r.x.bx = strategy; intdos(&r, &r);
    r.x.ax = 0x5803; r.x.bx = umbLink; intdos(&r, &r);
    r.h.ah = 0x1A; r.x.dx = oldDtaOff; sr.ds = oldDtaSeg;
    segread(&sr); sr.ds = oldDtaSeg; intdosx(&r, &r, &sr);
    r.h.ah = 0x50; r.x.bx = oldPsp; intdos(&r, &r);

    /* Everything back. */
    disable();
    fromXms(regionStart, bytes, 0);
    _fmemcpy(MK_FP(0, 0), (void far *)savedIvt, 1024);
    *(void far * far *)MK_FP(0, 0x23 * 4) = v23;
    *(void far * far *)MK_FP(0, 0x24 * 4) = v24;
    outportb(0x21, picLo); outportb(0xA1, picHi);
    enable();
    restoreVideo();
    if (mouseSaved) {
        segread(&sr);
        r.x.ax = 0x17; r.x.bx = mouseStateSize; r.x.dx = (unsigned)mouseState;
        sr.es = _DS;
        int86x(0x33, &r, &r, &sr);
    } else if (mousePoll) {
        r.x.ax = 1; int86(0x33, &r, &r);         /* undo the hide */
    }
    if (mousePoll) {                  /* redraw it where it was (if shown) */
        r.x.ax = 4; r.x.cx = mouseAtX; r.x.dx = mouseAtY; int86(0x33, &r, &r);
    }
    /* Keys pressed to end the saver are not for the program. */
    *(unsigned far *)MK_FP(0x40, 0x1A) = *(unsigned far *)MK_FP(0x40, 0x1C);
}

/* On our own stack (in our data segment, so SS = DS for the C code). */
static void startSaver(void)
{
    busy = 1;
    pending = 0;
    asm cli
    asm mov savedSS, ss
    asm mov savedSP, sp
    asm mov ax, ds
    asm mov ss, ax
    asm mov sp, stackTop
    asm sti
    runSaver();
    asm cli
    asm mov ss, savedSS
    asm mov sp, savedSP
    asm sti
    idleTicks = 0;
    busy = 0;
}

static int safeNow(int idleCall)
{
    if (busy || winActive || videoDepth || diskDepth) return 0;
    if (critErrPtr && *critErrPtr) return 0;
    if (!idleCall && *inDosPtr) return 0;
    if (!textMode()) return 0;
    if (!cfgInPrograms && curPspPtr && *curPspPtr != shellPsp) return 0;
    return 1;
}

/* ---- Interrupt handlers ------------------------------------------------ */
static void interrupt timerInt(void)
{
    (*oldTimer)();
    if (!resident || busy) return;
    if (idleTicks < 0xFFFFFF00UL) ++idleTicks;
    if (mousePoll && cfgMouse && !mouseDepth && !videoDepth && (++mousePhase & 1)) {
        unsigned mx, my, mb;
        asm push bp
        asm push ds
        asm mov ax, 3
        asm int 0x33
        asm pop ds
        asm pop bp
        asm mov mx, cx
        asm mov my, dx
        asm mov mb, bx
        if (mx != lastMouseX || my != lastMouseY || mb != lastMouseB) {
            mouseChanged |= (mx != lastMouseX) | ((my != lastMouseY) << 1) | ((mb != lastMouseB) << 2);
            lastMouseX = mx; lastMouseY = my; lastMouseB = mb;
            idleTicks = 0;
            pending = 0;
        }
    }
    if (idleTicks >= limitTicks) pending = 1;
    if (pending && safeNow(0)) startSaver();
}

static void interrupt idleInt(void)
{
    if (resident && pending && sdaPtr && safeNow(1)) {
        _fmemcpy((void far *)sdaBuf, sdaPtr, sdaSize);
        startSaver();
        _fmemcpy(sdaPtr, (void far *)sdaBuf, sdaSize);
    }
    _chain_intr(oldIdle);
}

static void interrupt keyboardInt(void)
{
    idleTicks = 0;
    if (!busy) pending = 0;
    _chain_intr(oldKbd);
}

static void setConfig(Byte saver, Byte wait, Byte flags)
{
    cfgSaver = saver > 4 ? 4 : saver;
    cfgWait = wait > 8 ? 3 : wait;
    cfgInPrograms = flags & 1;
    cfgMouse = (flags >> 1) & 1;
    if (!limitTicks || limitTicks >= TICKS_PER_MIN)
        limitTicks = waitMinutes[cfgWait] * TICKS_PER_MIN;
}

#pragma argsused
static void interrupt muxInt(unsigned bp, unsigned di, unsigned si,
                             unsigned ds, unsigned es, unsigned dx,
                             unsigned cx, unsigned bx, unsigned ax)
{
    if (ax == 0x1605) winActive = 1;            /* Windows starting */
    else if (ax == 0x1606) winActive = 0;       /* Windows ended */
    else if (ax == API_AX && bx == API_BX) {
        if (cx == 0) { ax = 0xFFFF; bx = _DS; }
        else if (cx == 1) { setConfig((Byte)dx, (Byte)(dx >> 8), (Byte)si); ax = 0; }
        else if (cx == 2) { idleTicks = limitTicks; pending = 1; ax = 0; }
        else if (cx == 3) {      /* status, for SSENGINE /STATUS */
            ax = busy | (pending << 1) | (winActive << 2) | (lastResult << 8);
            bx = (unsigned)(idleTicks * 10 / 182);
            cx = (unsigned)(limitTicks * 10 / 182);
            dx = (videoDepth ? 1 : 0) | (diskDepth ? 2 : 0) | (mouseDepth ? 4 : 0) |
                 (mousePoll ? 8 : 0) | (cfgMouse ? 16 : 0) | (sdaPtr ? 32 : 0) |
                 (textMode() ? 64 : 0) | (cfgInPrograms ? 128 : 0) | (mouseChanged << 8);
            si = lastMouseX; di = lastMouseY;
            mouseChanged = 0;
        }
        return;
    }
    _chain_intr(oldMux);
}

/* ======================================================================
   Installer (stays in memory too, but runs only once).
   ====================================================================== */
extern unsigned __heapbase;              /* Turbo C startup: end of BSS */
static unsigned residentParagraphs(void)
{
    return _DS - _psp + (unsigned)(((unsigned long)__heapbase + 15) >> 4);
}

static unsigned apiCall(unsigned cx, unsigned dx, unsigned si, unsigned *bxOut)
{
    union REGS q;
    q.x.ax = API_AX; q.x.bx = API_BX; q.x.cx = cx; q.x.dx = dx; q.x.si = si;
    int86(0x2F, &q, &q);
    if (bxOut) *bxOut = q.x.bx;
    return q.x.ax;
}

/* SSENGINE.CFG (written by SSSET.EXE): saver, wait, in programs (0 yes),
   mouse (0 yes), then the settings page's own values. */
static void readConfig(const char *path)
{
    FILE *f = fopen(path, "rt");
    unsigned v[4];
    if (!f) return;
    if (fscanf(f, "%u %u %u %u", &v[0], &v[1], &v[2], &v[3]) == 4)
        setConfig((Byte)v[0], (Byte)v[1], (Byte)((v[2] ? 0 : 1) | (v[3] ? 0 : 2)));
    fclose(f);
}

static int unload(unsigned seg)
{
    static const Byte vecs[] = { 0x08, 0x09, 0x28, 0x2F, 0x10, 0x13 };
    Vector far *p;
    unsigned i;
    unsigned char m = *(Byte far *)MK_FP(seg, FP_OFF(&mousePoll));
    for (i = 0; i < sizeof(vecs); ++i)
        if (FP_SEG(getvect(vecs[i])) != seg) {
            printf("Another program hooked INT %02Xh after SSENGINE: unload that first.\n", vecs[i]);
            return 1;
        }
    if (m && FP_SEG(getvect(0x33)) != seg) {
        puts("Another program hooked the mouse interrupt after SSENGINE.");
        return 1;
    }
    disable();
    p = (Vector far *)MK_FP(seg, FP_OFF(&oldTimer)); setvect(0x08, *p);
    p = (Vector far *)MK_FP(seg, FP_OFF(&oldKbd));   setvect(0x09, *p);
    p = (Vector far *)MK_FP(seg, FP_OFF(&oldIdle));  setvect(0x28, *p);
    p = (Vector far *)MK_FP(seg, FP_OFF(&oldMux));   setvect(0x2F, *p);
    p = (Vector far *)MK_FP(seg, FP_OFF(&oldVideo)); setvect(0x10, *p);
    p = (Vector far *)MK_FP(seg, FP_OFF(&oldDisk));  setvect(0x13, *p);
    if (m) { p = (Vector far *)MK_FP(seg, FP_OFF(&oldMouseApi)); setvect(0x33, *p); }
    enable();
    xmsEntry = *(void far * far *)MK_FP(seg, FP_OFF(&xmsEntry));
    xmsHandle = *(unsigned far *)MK_FP(seg, FP_OFF(&xmsHandle));
    asm mov ah, 0x0A
    asm mov dx, xmsHandle
    asm call dword ptr xmsEntry
    {
        unsigned env = *(unsigned far *)MK_FP(seg, 0x2C);
        if (env) freemem(env);
    }
    freemem(seg);
    puts("SSENGINE unloaded.");
    return 0;
}

/* Live view of the engine for 15 seconds: whether idle time counts up and
   what keeps the saver from starting. The saver may start during it. */
static int showStatus(void)
{
    union REGS q;
    unsigned s, flags, inDos;
    Byte far *inDosFlag;
    struct SREGS qs;
    segread(&qs);
    q.h.ah = 0x34; intdosx(&q, &q, &qs);
    inDosFlag = (Byte far *)MK_FP(qs.es, q.x.bx);
    puts("SSENGINE status - don't touch the keyboard or mouse (15 s).");
    for (s = 0; s < 15; ++s) {
        q.x.ax = API_AX; q.x.bx = API_BX; q.x.cx = 3;
        int86(0x2F, &q, &q);
        flags = q.x.dx;
        inDos = *inDosFlag;
        printf("idle %4us of %4us  pending %u  busy %u  windows %u  last %u  "
               "videoBIOS %u disk %u mouse-call %u  mouse %s  textmode %u  inDOS %u\n",
               q.x.bx, q.x.cx, (q.x.ax >> 1) & 1, q.x.ax & 1, (q.x.ax >> 2) & 1,
               q.x.ax >> 8, flags & 1, (flags >> 1) & 1, (flags >> 2) & 1,
               !(flags & 8) ? "none" : (flags & 16) ? "polled" : "ignored",
               (flags >> 6) & 1, inDos);
        printf("   mouse changed: x %u y %u buttons %u   at %u,%u\n", (flags >> 8) & 1, (flags >> 9) & 1, (flags >> 10) & 1, q.x.si, q.x.di);
        delay(1000);
    }
    puts("idle must count up by 1 each second; if it stays near 0, something");
    puts("(mouse or keyboard) reports activity. 'last': 0 ran, 1 memory chain,");
    puts("2 XMS copy, 3 the saver EXE could not start.");
    return 0;
}
static void usage(void)
{
    puts("SSENGINE - screensaver engine (runs BUBBLES.EXE / MATRIX.EXE when idle)");
    puts("  SSENGINE            main screen: choose saver, settings (SSSET.EXE)");
    puts("  SSENGINE /LOAD      load it (low, last in AUTOEXEC; needs HIMEM)");
    puts("  SSENGINE /NOW       start the screensaver now");
    puts("  SSENGINE /STATUS    what the engine sees (don't touch keys or mouse)");
    puts("  SSENGINE /U         unload");
}

int main(int argc, char **argv)
{
    unsigned seg = 0, paragraphs, kb, i, waitSeconds = 0;
    char drive[MAXDRIVE], dir[MAXDIR], path[96];
    int installed;

    fnsplit(argv[0], drive, dir, 0, 0);
    strcpy(saverDir, drive);
    strcat(saverDir, dir);
    installed = apiCall(0, 0, 0, &seg) == 0xFFFF;

    if (argc < 2 || !stricmp(argv[1], "-settings") || !stricmp(argv[1], "/SETTINGS")) {
        unsigned sv, wt, fl;
        sprintf(path, "%sSSSET.EXE", saverDir);
        if (spawnl(P_WAIT, path, path, 0) < 0) { printf("Cannot run %s\n", path); return 1; }
        if (installed) {          /* the new settings, to the resident copy */
            sprintf(path, "%sSSENGINE.CFG", saverDir);
            readConfig(path);
            sv = cfgSaver; wt = cfgWait;
            fl = cfgInPrograms | (cfgMouse << 1);
            apiCall(1, sv | (wt << 8), fl, 0);
        }
        return 0;
    }
    if (argc > 1 && !stricmp(argv[1], "/U")) {
        if (!installed) { puts("SSENGINE is not loaded."); return 1; }
        return unload(seg);
    }
    if (argc > 1 && !stricmp(argv[1], "/STATUS")) {
        if (!installed) { puts("SSENGINE is not loaded."); return 1; }
        return showStatus();
    }
    if (argc > 1 && !stricmp(argv[1], "/NOW")) {
        if (!installed) { puts("SSENGINE is not loaded."); return 1; }
        apiCall(2, 0, 0, 0);
        return 0;
    }
    if (argc > 1 && !strnicmp(argv[1], "/WAIT:", 6)) waitSeconds = atoi(argv[1] + 6);
    else if (stricmp(argv[1], "/LOAD")) { usage(); return 1; }
    if (installed) { puts("SSENGINE is already loaded (SSENGINE /U unloads it)."); return 1; }

    sprintf(path, "%sSSENGINE.CFG", saverDir);
    readConfig(path);
    if (waitSeconds) limitTicks = waitSeconds * 182UL / 10;

    /* XMS for the swap. */
    r.x.ax = 0x4300; int86(0x2F, &r, &r);
    if (r.h.al != 0x80) { puts("SSENGINE needs an XMS driver (HIMEM.SYS)."); return 1; }
    segread(&sr);
    r.x.ax = 0x4310; int86x(0x2F, &r, &r, &sr);
    xmsEntry = MK_FP(sr.es, r.x.bx);
    paragraphs = residentParagraphs();
    if (paragraphs < 0x100) { puts("SSENGINE: could not size its resident part."); return 1; }
    if (_psp >= 0xA000) { puts("Load SSENGINE low (not with LH)."); return 1; }
    regionStart = _psp + paragraphs;
    xmsVideoOff = ((unsigned long)(0xA000 - regionStart) * 16 + 1023) & ~1023UL;
    kb = (unsigned)(xmsVideoOff / 1024) + 64;
    asm mov ah, 0x09
    asm mov dx, kb
    asm call dword ptr xmsEntry
    asm mov i, ax
    asm mov xmsHandle, dx
    if (i != 1) { printf("SSENGINE: not enough XMS (%u KB needed).\n", kb); return 1; }

    /* DOS: InDOS and critical-error flags, swappable data area (holds
       the current PSP at +10h). */
    segread(&sr);
    r.h.ah = 0x34; intdosx(&r, &r, &sr);
    inDosPtr = (Byte far *)MK_FP(sr.es, r.x.bx);
    critErrPtr = r.x.bx ? (Byte far *)MK_FP(sr.es, r.x.bx - 1) : 0;
    segread(&sr);
    r.x.ax = 0x5D06; intdosx(&r, &r, &sr);
    if (!r.x.cflag && r.x.cx && r.x.cx <= sizeof(sdaBuf)) {
        sdaPtr = (Byte far *)MK_FP(sr.ds, r.x.si);
        sdaSize = r.x.cx;
        if (*(unsigned far *)(sdaPtr + 0x10) == _psp) {
            curPspPtr = (unsigned far *)(sdaPtr + 0x10);
            shellPsp = *(unsigned far *)MK_FP(_psp, 0x16);
        }
    }

    /* Mouse: state size, and its hardware interrupt for activity. */
    {
        Vector m = getvect(0x33);
        if (m && *(Byte far *)m != 0xCF) {
            r.x.ax = 0x15; r.x.bx = 0; int86(0x33, &r, &r);
            if (r.x.bx && r.x.bx <= sizeof(mouseState)) mouseStateSize = r.x.bx;
            mousePoll = 1;
        }
    }

    stackTop = (unsigned)(stack + sizeof(stack));
    oldTimer = getvect(0x08);
    oldKbd = getvect(0x09);
    oldIdle = getvect(0x28);
    oldMux = getvect(0x2F);
    oldVideo = getvect(0x10);
    oldDisk = getvect(0x13);
    memcpy(stub13, stub10, sizeof(stub10));
    memcpy(stub33, stub10, sizeof(stub33));
    patchStub(stub10, (unsigned)&videoDepth, (unsigned)&oldVideo);
    patchStub(stub13, (unsigned)&diskDepth, (unsigned)&oldDisk);
    oldMouseApi = getvect(0x33);
    patchStub(stub33, (unsigned)&mouseDepth, (unsigned)&oldMouseApi);
    disable();
    SET_VECTOR(0x08, timerInt);
    SET_VECTOR(0x09, keyboardInt);
    SET_VECTOR(0x28, idleInt);
    SET_VECTOR(0x2F, muxInt);
    setvect(0x10, (Vector)MK_FP(_CS, (unsigned)stub10));
    setvect(0x13, (Vector)MK_FP(_CS, (unsigned)stub13));
    if (mousePoll) setvect(0x33, (Vector)MK_FP(_CS, (unsigned)stub33));
    _fmemcpy((void far *)installIvt, MK_FP(0, 0), 1024);
    resident = 1;
    enable();

    printf("SSENGINE loaded: %s after %u %s idle%s. Resident %u bytes, XMS %u KB.\n",
           cfgSaver == 4 ? "all savers in turn" : saverFiles[cfgSaver],
           waitSeconds ? waitSeconds : waitMinutes[cfgWait],
           waitSeconds ? "s" : "min",
           cfgInPrograms ? ", also in text programs" : ", at the DOS prompt only",
           paragraphs * 16, kb);
    if (!sdaPtr) puts("(No DOS swappable data area: it can't start at the DOS prompt.)");
    fflush(stdout);
    keep(0, paragraphs);
    return 0;
}
