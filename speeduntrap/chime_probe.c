/*
 * SSH-only audio ownership probe. No RHMI, overlay, GPS, or A2I 0x36 steal.
 *
 * OEM nav does not "own HighSync from a third-party process".
 * CDevSpeechPrompter (inside HmiMain3D) is in play; ConnectionMaster
 * then holds 0x33 until stopPrompt. We cannot become that object.
 *
 * Public jacinto DSIs other OEM apps use for a held mix:
 *   Jingle.DMMNBTJingle     method 0  jingID uint8 (FUN_0822179c +0x40=1)
 *   WPRing.DMMWavePlayer    method 0 executeCommand(0=start,1=stop)
 *                           method 1 sampleConfiguration(path, variant, u16)
 *   PSineWaveGenerator      method 0 start 6 bytes, method 1 stop
 *
 * Copy to /fs/sda0/chime_probe and run from Putty. Leave HmiMain3D up.
 */

#define _QNX_SOURCE
#include "speeduntrap_ccs.h"
#include "chime_pcm.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/neutrino.h>
#include <sys/netmgr.h>
#include <sys/iomsg.h>

extern int SBOpen(const char *path);
extern int SBClose(int fd);
extern int SBAttachInterface(int fd, const char *name, unsigned short maj,
                             unsigned short min, void *info);
extern int SBDetachInterface(int fd, int id0, int id1);

#define HDR_VER 4
#define WAV_PATH "/fs/sda0/radar/chime.wav"
#define OEM_RING "/opt/sys/data/wave/ring/BMW_ringtone.wav"

static volatile int g_run = 1;
static uint32_t g_am_note;
static uint32_t g_am_note_src;
static uint32_t g_am_note_b;
static uint32_t g_am_note_c;

struct DsiBuf {
    uint8_t p[512];
    uint32_t n;
};

typedef struct {
    char tag[32];
    char iface[80];
    uint8_t hdr;
    uint32_t seq;
    uint32_t party[4];
    int sfd;
    int coid;
    int chid;
    int mchid;
    int schid;
    pthread_mutex_t lk;
    pthread_t th;
    volatile int ok;
    volatile int stop;
} Dsi;

static void wr_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void db_align(struct DsiBuf *b, unsigned a)
{
    while (b->n & (a - 1))
        b->p[b->n++] = 0;
}

static void db_u32(struct DsiBuf *b, uint32_t v)
{
    db_align(b, 4);
    wr_u32(b->p + b->n, v);
    b->n += 4;
}

static void db_u16(struct DsiBuf *b, uint16_t v)
{
    db_align(b, 2);
    b->p[b->n++] = (uint8_t)(v & 0xFF);
    b->p[b->n++] = (uint8_t)(v >> 8);
}

static void db_str(struct DsiBuf *b, const char *s)
{
    uint32_t n = (uint32_t)strlen(s);

    db_u32(b, n);
    memcpy(b->p + b->n, s, n);
    b->n += n;
    db_align(b, 4);
}

/* CHBDSIOStream::write(CHBString): uint32 (strlen+1) then bytes including NUL.
 * The previous path send used db_str (no type tag, no NUL) and crashed 274518. */
static void db_chb(struct DsiBuf *b, const char *s)
{
    uint32_t n = (uint32_t)strlen(s) + 1;

    db_u32(b, n);
    if (b->n + n > sizeof(b->p))
        n = (uint32_t)(sizeof(b->p) - b->n);
    memcpy(b->p + b->n, s, n);
    b->n += n;
}

/* Packed uint8 — CHBDSIOStream::write<unsigned char> is 1 byte, no 4-align. */
static void db_u8(struct DsiBuf *b, uint8_t v)
{
    if (b->n < sizeof(b->p))
        b->p[b->n++] = v;
}

static void fill_hdr(const Dsi *d, uint8_t *h, uint32_t command, uint32_t payload_n)
{
    memset(h, 0, DSI_MSGHDR_SIZE);
    wr_u32(h + 0, DSI_RESULT_OK);
    h[4] = d->hdr;
    memcpy(h + 8, d->party, 16);
    wr_u32(h + 0x18, command);
    wr_u32(h + 0x20, payload_n);
}

static int probe_target(Dsi *d, uint32_t nd, pid_t pid, int chid)
{
    uint8_t hdr[DSI_MSGHDR_SIZE];
    int32_t cinfo[4];
    int32_t reply[4];
    iov_t siov[2], riov[1];
    int coid, n, rnd;
    uint64_t to = 200000000ULL;

    printf("probe: %s ConnectAttach nd=%u pid=%d chid=%d party=%u %u %u %u\n",
           d->tag, nd, (int)pid, chid,
           d->party[0], d->party[1], d->party[2], d->party[3]);
    coid = ConnectAttach(nd, pid, chid, _NTO_SIDE_CHANNEL, _NTO_COF_CLOEXEC);
    if (coid < 0) {
        printf("probe: %s ConnectAttach FAIL errno=%d (%s)\n",
               d->tag, errno, strerror(errno));
        return -1;
    }
    rnd = netmgr_remote_nd((int)nd, 0);
    if (rnd < 0)
        rnd = 0;
    memset(cinfo, 0, sizeof(cinfo));
    cinfo[0] = d->chid;
    cinfo[1] = d->chid;
    cinfo[2] = (int32_t)getpid();
    cinfo[3] = rnd;
    fill_hdr(d, hdr, DSI_CMD_CONNECT, DSI_CONNECT_INFO_SIZE);
    SETIOV(&siov[0], hdr, DSI_MSGHDR_SIZE);
    SETIOV(&siov[1], cinfo, DSI_CONNECT_INFO_SIZE);
    memset(reply, 0, sizeof(reply));
    SETIOV(&riov[0], reply, sizeof(reply));
    TimerTimeout(CLOCK_REALTIME, _NTO_TIMEOUT_SEND, NULL, &to, NULL);
    n = MsgSendv(coid, siov, 2, riov, 1);
    if (n < 0) {
        printf("probe: %s ConnectRequest FAIL nd=%u pid=%d chid=%d errno=%d (%s)\n",
               d->tag, nd, (int)pid, chid, errno, strerror(errno));
        ConnectDetach(coid);
        return -1;
    }
    printf("probe: %s ConnectRequest ok coid=%d n=%d rnd=%d reply=%d %d %d %d\n",
           d->tag, coid, n, rnd, reply[0], reply[1], reply[2], reply[3]);
    return coid;
}

static void dump_info(const char *tag, const SConnectionInfo *info)
{
    const int32_t *w = (const int32_t *)info;
    int i;

    printf("probe: %s SConnectionInfo", tag);
    for (i = 0; i < 8; i++)
        printf(" [%d]=%d/0x%x", i, (int)w[i], (unsigned)w[i]);
    printf("\n");
}

static int dsi_send(Dsi *d, uint32_t reqtype, uint32_t extra2,
                    const struct DsiBuf *args)
{
    uint8_t hdr[DSI_MSGHDR_SIZE];
    uint32_t info[4];
    uint8_t rbuf[256];
    iov_t siov[3], riov[2];
    uint32_t rhdr[10];
    uint32_t payn;
    int n, niov;

    if (d->coid < 0)
        return -1;
    payn = args ? args->n : 0;
    if (reqtype == DSI_REQTYPE_REQUEST) {
        unsigned i, show = payn > 24 ? 24 : payn;

        printf("probe: %s send method=%u %u bytes", d->tag, extra2, payn);
        for (i = 0; i < show; i++)
            printf(" %02X", args ? args->p[i] : 0);
        printf("\n");
    }
    memset(info, 0, sizeof(info));
    info[1] = reqtype;
    info[2] = extra2;
    fill_hdr(d, hdr, DSI_CMD_DATA_REQUEST, DSI_REQINFO_SIZE + payn);
    SETIOV(&siov[0], hdr, DSI_MSGHDR_SIZE);
    SETIOV(&siov[1], info, DSI_REQINFO_SIZE);
    niov = 2;
    if (payn) {
        SETIOV(&siov[2], args->p, payn);
        niov = 3;
    }
    memset(rhdr, 0, sizeof(rhdr));
    memset(rbuf, 0, sizeof(rbuf));
    SETIOV(&riov[0], rhdr, sizeof(rhdr));
    SETIOV(&riov[1], rbuf, sizeof(rbuf));
    pthread_mutex_lock(&d->lk);
    info[3] = d->seq;
    n = MsgSendv(d->coid, siov, niov, riov, 2);
    if (n >= 0)
        d->seq++;
    pthread_mutex_unlock(&d->lk);
    if (n < 0) {
        printf("probe: %s MsgSendv extra2=0x%X errno=%d (%s)\n",
               d->tag, extra2, errno, strerror(errno));
        return -1;
    }
    if (reqtype == DSI_REQTYPE_REQUEST) {
        unsigned i, show = 16;

        printf("probe: %s reply method=%u n=%d res=0x%x pay",
               d->tag, extra2, n, rhdr[0]);
        if (n > 0 && (unsigned)n < show)
            show = (unsigned)n;
        for (i = 0; i < show; i++)
            printf(" %02X", rbuf[i]);
        printf("\n");
    }
    return 0;
}

static void dump_rx(const char *tag, int rcvid, const uint8_t *p, uint32_t n)
{
    uint32_t extra2 = 0, argsn = 0, i, show;
    const uint8_t *args;

    printf("probe: %s rx rcvid=%d n=%u", tag, rcvid, n);
    if (n >= DSI_MSGHDR_SIZE + DSI_REQINFO_SIZE) {
        extra2 = rd_u32(p + DSI_MSGHDR_SIZE + 8);
        args = p + DSI_MSGHDR_SIZE + DSI_REQINFO_SIZE;
        argsn = n - (DSI_MSGHDR_SIZE + DSI_REQINFO_SIZE);
        printf(" extra2=0x%08X pay", extra2);
        show = argsn > 24 ? 24 : argsn;
        for (i = 0; i < show; i++)
            printf(" %02X", args[i]);
        if (argsn > show)
            printf(" ...");
        if (extra2 == 0xC0000000u && argsn >= 4)
            printf("\nprobe: %s state %u", tag, rd_u32(args));
        if (extra2 == 0xC0000001u && argsn >= 4) {
            if (strcmp(tag, "AM") == 0) {
                uint32_t nrec = rd_u32(args), r, off;

                printf("\nprobe: %s catalog n=%u", tag, nrec);
                for (r = 0; r < nrec && 4 + (r + 1) * 12 <= argsn; r++) {
                    off = 4 + r * 12;
                    printf("  [%u]=src=0x%x a=%u b=%u", r,
                           rd_u32(args + off),
                           rd_u32(args + off + 4),
                           rd_u32(args + off + 8));
                }
            } else {
                printf("\nprobe: %s attr 0xC0000001=%u", tag, rd_u32(args));
            }
        }
        if (extra2 >= 0x80000003u && extra2 <= 0x80000007u && argsn >= 8 &&
            strcmp(tag, "AM") == 0) {
            g_am_note = extra2;
            g_am_note_src = rd_u32(args);
            g_am_note_b = rd_u32(args + 4);
            g_am_note_c = argsn >= 12 ? rd_u32(args + 8) : 0;
            printf("\nprobe: AM note extra2=0x%08X src=0x%x sink=%u extra=%u",
                   extra2, g_am_note_src, g_am_note_b, g_am_note_c);
        }
        /* Jingle 0x80000001 is {u32 result, u8 jingID}. NbtDiag FUN_0816e2fa:
         * result 0 = OK, else NRC 0x22. */
        if (extra2 == 0x80000001u && argsn == 5)
            printf("\nprobe: %s Klangzeichen result=%u jingID=0x%02X %s",
                   tag, rd_u32(args), args[4],
                   rd_u32(args) == 0 ? "OK" : "FAIL");
        else if (extra2 == 0x80000001u && argsn >= 16)
            printf("\nprobe: %s sampleConfiguration OK id=0x%02X extra=0x%04X dur=%u",
                   tag, (unsigned)args[4],
                   (unsigned)args[6] | ((unsigned)args[7] << 8),
                   (unsigned)args[14] | ((unsigned)args[15] << 8));
        else if ((extra2 == 0x80000000u || extra2 == 0x80000001u) && argsn == 0)
            printf("\nprobe: %s async extra2=0x%08X void-OK", tag, extra2);
        else if (extra2 == 0x80000000u &&
                 (strcmp(tag, "ASRC") == 0 || strcmp(tag, "ROUTE") == 0) &&
                 argsn >= 16) {
            uint32_t tagv = rd_u32(args + 12);

            printf("\nprobe: %s method0 echo a=%u b=%u c=%u extra_tag=%u",
                   tag, rd_u32(args), rd_u32(args + 4), rd_u32(args + 8), tagv);
            if (tagv == 1 && argsn >= 20) {
                uint32_t sz = rd_u32(args + 16), i;

                printf(" buf n=%u", sz);
                for (i = 0; i < sz && 20 + i < argsn; i++)
                    printf(" %02X", args[20 + i]);
            } else if (argsn >= 24) {
                printf(" extra=0x%x stat=%u", rd_u32(args + 16), rd_u32(args + 20));
            } else if (argsn >= 20) {
                printf(" extra=0x%x", rd_u32(args + 16));
            }
        }
        else if ((extra2 == 0x80000000u || extra2 == 0x80000001u) && argsn >= 4)
            printf("\nprobe: %s async extra2=0x%08X result=%u %s",
                   tag, extra2, rd_u32(args),
                   rd_u32(args) == 0 ? "OK" : "FAIL");
    } else {
        printf(" hdr");
        show = n > 24 ? 24 : n;
        for (i = 0; i < show; i++)
            printf(" %02X", p[i]);
    }
    printf("\n");
}

static void *rx_thread(void *arg)
{
    Dsi *d = (Dsi *)arg;
    unsigned ticks = 0;

    printf("probe: %s rx thread chid=%d\n", d->tag, d->chid);
    while (!d->stop && g_run) {
        uint8_t buf[1024];
        struct _msg_info mi;
        int rcvid;
        uint64_t to = 250000000ULL;

        TimerTimeout(CLOCK_REALTIME, _NTO_TIMEOUT_RECEIVE, NULL, &to, NULL);
        rcvid = MsgReceive(d->chid, buf, sizeof(buf), &mi);
        if (rcvid < 0) {
            if (errno == ETIMEDOUT || errno == EINTR) {
                if ((++ticks % 8) == 0)
                    printf("probe: %s rx waiting\n", d->tag);
                continue;
            }
            printf("probe: %s MsgReceive errno=%d (%s)\n",
                   d->tag, errno, strerror(errno));
            break;
        }
        if (rcvid == 0) {
            printf("probe: %s rx pulse\n", d->tag);
            continue;
        }
        dump_rx(d->tag, rcvid, buf, (uint32_t)mi.msglen);
        MsgReply(rcvid, 0, NULL, 0);
    }
    return NULL;
}

static void subscribe(Dsi *d)
{
    static const uint32_t kAttrs[] = {
        0xC0000000u, 0xC0000001u, 0xC0000002u, 0xC0000003u,
        0x80000000u, 0x80000001u, 0x80000002u, 0x80000003u,
        0x80000004u, 0x80000005u, 0x80000006u, 0x80000007u
    };
    unsigned i;

    for (i = 0; i < sizeof(kAttrs) / sizeof(kAttrs[0]); i++)
        dsi_send(d, DSI_REQTYPE_NOTIFY, kAttrs[i], NULL);
}

static int connect_live(Dsi *d, const SConnectionInfo *info)
{
    int coid = -1;

    d->chid = ChannelCreate(0);
    if (d->chid < 0) {
        printf("probe: %s ChannelCreate errno=%d (%s)\n",
               d->tag, errno, strerror(errno));
        return -1;
    }
    d->hdr = HDR_VER;
    /* Party must be in ConnectRequest. Probe sent zeros; AM/GPS set extra[] first
     * and jacinto then routes 0xC0000001 / fused updates to our chid. */
    d->party[0] = (uint32_t)info->extra[0];
    d->party[1] = (uint32_t)info->extra[1];
    d->party[2] = (uint32_t)info->extra[2];
    d->party[3] = (uint32_t)info->extra[3];
    /* pid=0 + mchid=274518 is intel WPRing. Jacinto 4106/7 void-acks that party
     * with no 0x80000000 — do not fall through to AudioProcess. */
    if (info->pid != 0)
        coid = probe_target(d, (uint32_t)info->pid, (pid_t)info->mchid, info->schid);
    if (coid < 0)
        coid = probe_target(d, 0, (pid_t)info->mchid, info->schid);
    if (coid < 0)
        coid = probe_target(d, (uint32_t)info->nd, (pid_t)info->mchid, info->schid);
    if (coid < 0 && info->nd != 1)
        coid = probe_target(d, 1, (pid_t)info->mchid, info->schid);
    if (coid < 0) {
        d->hdr = 0;
        coid = probe_target(d, (uint32_t)info->nd, (pid_t)info->mchid, info->schid);
    }
    if (coid < 0) {
        ChannelDestroy(d->chid);
        d->chid = -1;
        return -1;
    }
    d->coid = coid;
    d->mchid = info->mchid;
    d->schid = info->schid;
    d->party[0] = (uint32_t)info->extra[0];
    d->party[1] = (uint32_t)info->extra[1];
    d->party[2] = (uint32_t)info->extra[2];
    d->party[3] = (uint32_t)info->extra[3];
    return 0;
}

static int dsi_open(Dsi *d, const char *tag, const char *iface,
                    unsigned short maj, unsigned short min)
{
    SConnectionInfo info;
    const char *path = DSI_SB_PATH;
    char *env;

    memset(d, 0, sizeof(*d));
    snprintf(d->tag, sizeof(d->tag), "%s", tag);
    d->coid = -1;
    d->chid = -1;
    d->sfd = -1;
    d->seq = 1;
    d->hdr = HDR_VER;
    pthread_mutex_init(&d->lk, NULL);
    env = getenv("SB_PATH");
    if (env && env[0])
        path = env;
    d->sfd = SBOpen(path);
    if (d->sfd < 0) {
        printf("probe: %s SBOpen errno=%d (%s)\n", tag, errno, strerror(errno));
        return -1;
    }
    memset(&info, 0, sizeof(info));
    if (SBAttachInterface(d->sfd, iface, maj, min, &info) != 0) {
        printf("probe: %s SBAttach %s %u.%u FAIL errno=%d (%s)\n",
               tag, iface, maj, min, errno, strerror(errno));
        SBClose(d->sfd);
        d->sfd = -1;
        return -1;
    }
    snprintf(d->iface, sizeof(d->iface), "%s %u.%u", iface, maj, min);
    printf("probe: %s attached %s nd=%d pid=%d mchid=%d schid=%d\n",
           tag, d->iface, info.nd, info.pid, info.mchid, info.schid);
    dump_info(tag, &info);
    if (connect_live(d, &info) != 0) {
        printf("probe: %s no live DSI channel\n", tag);
        SBDetachInterface(d->sfd, info.mchid, info.schid);
        SBClose(d->sfd);
        d->sfd = -1;
        return -1;
    }
    d->ok = 1;
    if (pthread_create(&d->th, NULL, rx_thread, d) != 0) {
        printf("probe: %s rx thread failed\n", tag);
        return -1;
    }
    pthread_detach(d->th);
    usleep(50000);
    subscribe(d);
    printf("probe: %s ready (rx before subscribe)\n", d->iface);
    return 0;
}

static int dsi_open_vers(Dsi *d, const char *tag, const char *iface)
{
    static const unsigned short kVer[][2] = {
        { 1, 0 }, { 2, 1 }, { 2, 0 }, { 3, 0 }, { 0, 3 }, { 1, 5 }, { 4, 4 }
    };
    unsigned i;

    for (i = 0; i < sizeof(kVer) / sizeof(kVer[0]); i++) {
        if (dsi_open(d, tag, iface, kVer[i][0], kVer[i][1]) == 0)
            return 0;
    }
    return -1;
}

static void dsi_close(Dsi *d)
{
    d->stop = 1;
    usleep(250000);
    if (d->coid >= 0)
        ConnectDetach(d->coid);
    if (d->chid >= 0)
        ChannelDestroy(d->chid);
    if (d->sfd >= 0) {
        if (d->mchid || d->schid)
            SBDetachInterface(d->sfd, d->mchid, d->schid);
        SBClose(d->sfd);
    }
    d->ok = 0;
}

static int attach_only(const char *iface, unsigned short maj, unsigned short min)
{
    SConnectionInfo info;
    const char *path = DSI_SB_PATH;
    char *env;
    int sfd;

    env = getenv("SB_PATH");
    if (env && env[0])
        path = env;
    sfd = SBOpen(path);
    if (sfd < 0) {
        printf("probe: SBOpen errno=%d (%s)\n", errno, strerror(errno));
        return -1;
    }
    memset(&info, 0, sizeof(info));
    if (SBAttachInterface(sfd, iface, maj, min, &info) != 0) {
        printf("probe: LIST  %s %u.%-2u  FAIL  errno=%d (%s)\n",
               iface, maj, min, errno, strerror(errno));
        SBClose(sfd);
        return -1;
    }
    printf("probe: LIST  %s %u.%-2u  OK    nd=%d pid=%d mchid=%d schid=%d\n",
           iface, maj, min, info.nd, info.pid, info.mchid, info.schid);
    SBDetachInterface(sfd, info.mchid, info.schid);
    SBClose(sfd);
    return 0;
}

static void on_sig(int sig)
{
    (void)sig;
    g_run = 0;
}

static void wait_s(int sec)
{
    int i;

    for (i = 0; i < sec * 10 && g_run; i++)
        usleep(100000);
}

static int write_wav(const char *path)
{
    FILE *f;
    uint32_t data = (uint32_t)CHIME_NSAMP * 2u;
    uint32_t riff = 36u + data;
    uint32_t rate = CHIME_RATE;
    uint32_t byterate = rate * 2u;
    uint16_t fmt = 1, ch = 1, align = 2, bits = 16;
    uint32_t chunk16 = 16;

    f = fopen(path, "wb");
    if (!f) {
        printf("probe: fopen %s errno=%d (%s)\n", path, errno, strerror(errno));
        return -1;
    }
    fwrite("RIFF", 1, 4, f);
    fwrite(&riff, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&chunk16, 4, 1, f);
    fwrite(&fmt, 2, 1, f);
    fwrite(&ch, 2, 1, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&byterate, 4, 1, f);
    fwrite(&align, 2, 1, f);
    fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&data, 4, 1, f);
    fwrite(chime_pcm, 2, (size_t)CHIME_NSAMP, f);
    fclose(f);
    printf("probe: wrote %s  %u samples  %u Hz mono\n",
           path, (unsigned)CHIME_NSAMP, CHIME_RATE);
    return 0;
}

static int cmd_list(void)
{
    static const char *kIfaces[] = {
        "Jingle.DMMNBTJingle",
        "WPRing.DMMWavePlayer",
        "PSineWaveGenerator.DMMNBTSineWaveGenerator",
        "ConnectionMaster.DMMNBTConnectionMaster",
        "AudioManagement.DMMAudioManagement",
        "AudioManagement.DMMAudioManagementNBT",
        "AudioMaster.DMMNBTAudioMaster",
        "WPRing.DMMAudioSource",
        "AudioRouter.DMMRouting",
        "SDSNavAudioControl.DMMAudioSource",
        "SDSAudioControl.DMMAudioSource",
        "TTS_ADR",
        "Speech.DSIPrompter",
        "Speech.DMMPrompter",
        "iSpeech.DSISpeech",
        "iSpeech.DMMSpeech",
        NULL
    };
    static const unsigned short kVer[][2] = {
        { 1, 0 }, { 2, 1 }, { 2, 0 }, { 3, 0 }, { 0, 3 }, { 1, 5 }
    };
    int i, v, hits = 0;

    printf("probe: listing jacinto/intel DSI (SBAttach only)\n");
    for (i = 0; kIfaces[i]; i++) {
        for (v = 0; v < (int)(sizeof(kVer) / sizeof(kVer[0])); v++) {
            if (attach_only(kIfaces[i], kVer[v][0], kVer[v][1]) == 0)
                hits++;
        }
    }
    printf("probe: list done  hits=%d\n", hits);
    return hits > 0 ? 0 : 1;
}

static void jingle_send(Dsi *j, unsigned id)
{
    struct DsiBuf a;

    /* FUN_0822179c: +0x40=1, pCVar4[0x48]=jingID as uint8. */
    memset(&a, 0, sizeof(a));
    a.p[a.n++] = (uint8_t)id;
    printf("probe: Jingle method 0 jingID=0x%02X as u8\n", id);
    dsi_send(j, DSI_REQTYPE_REQUEST, 0, &a);
}

static int cmd_jingle(unsigned id)
{
    /* NbtDiag DAT_082c07f0: routine 1..0x13 -> 05 01 02 06 0B 0C 13 08 09 ... */
    static const unsigned kSweep[] = { 0x05, 0x01, 0x02, 0x06, 0x0B, 0x0C };
    Dsi j;
    unsigned i;

    memset(&j, 0, sizeof(j));
    if (dsi_open_vers(&j, "JINGLE", "Jingle.DMMNBTJingle") != 0) {
        printf("probe: Jingle.DMMNBTJingle attach failed\n");
        return 1;
    }
    wait_s(1);
    if (id != 0) {
        jingle_send(&j, id);
        wait_s(3);
    } else {
        printf("probe: sweep NbtDiag jingID as u8 (was u32, no 0x80000001)\n");
        for (i = 0; i < sizeof(kSweep) / sizeof(kSweep[0]) && g_run; i++) {
            jingle_send(&j, kSweep[i]);
            wait_s(2);
        }
    }
    dsi_close(&j);
    return 0;
}

static void wave_cmd(Dsi *w, uint32_t cmd)
{
    struct DsiBuf a;

    memset(&a, 0, sizeof(a));
    db_u32(&a, cmd);
    /* Connectivity requestStart = executeCommand(0), requestStop = (1).
     * +0x40=4, uint32 only. */
    printf("probe: WavePlayer method 0 executeCommand(%u) %s\n",
           cmd, cmd == 0 ? "START" : cmd == 1 ? "STOP" : "?");
    dsi_send(w, DSI_REQTYPE_REQUEST, 0, &a);
}

static void wave_cfg_id(Dsi *w, uint16_t id)
{
    struct DsiBuf a;

    /* FUN_08091261: variant type 1 + uint16 sample id (FUN_083f86f4 = 0x1A).
     * FUN_08090f7a: type 1 + 0xFFFF. Then uint16 1000. Ints 4-aligned. */
    memset(&a, 0, sizeof(a));
    db_u32(&a, 1);
    db_u16(&a, id);
    db_u32(&a, 1);
    db_u16(&a, 0xFFFF);
    db_u16(&a, 1000);
    printf("probe: WavePlayer method 1 sampleConfiguration type1 id=0x%02X (%u bytes)\n",
           id, a.n);
    dsi_send(w, DSI_REQTYPE_REQUEST, 1, &a);
}

static void wave_cfg_path(Dsi *w, const char *path)
{
    struct DsiBuf a;

    /* FUN_08091261 type 2 = CHBString (FUN_080912c6). Then FUN_08090f7a
     * type 1 + 0xFFFF, uint16 duration. */
    memset(&a, 0, sizeof(a));
    db_u32(&a, 2);
    db_chb(&a, path);
    db_u32(&a, 1);
    db_u16(&a, 0xFFFF);
    db_u16(&a, 1000);
    printf("probe: WavePlayer method 1 type2 CHBString '%s' (%u bytes)\n",
           path, a.n);
    dsi_send(w, DSI_REQTYPE_REQUEST, 1, &a);
}

static int cmd_wave(const char *path)
{
    static const uint16_t kId[] = { 0x1A, 0x16, 0x1B, 0x1C, 0x01 };
    Dsi w;
    unsigned i;

    (void)path;
    memset(&w, 0, sizeof(w));
    if (dsi_open_vers(&w, "WAVE", "WPRing.DMMWavePlayer") != 0) {
        printf("probe: WPRing.DMMWavePlayer attach failed\n");
        return 1;
    }
    printf("probe: type 0 was result=2 (no sample). Sweep OEM uint16 ids\n");
    for (i = 0; i < sizeof(kId) / sizeof(kId[0]) && g_run; i++) {
        wave_cfg_id(&w, kId[i]);
        wait_s(1);
        printf("probe: listen 3 s after START id=0x%02X\n", kId[i]);
        wave_cmd(&w, 0);
        wait_s(3);
        wave_cmd(&w, 1);
        usleep(200000);
    }
    dsi_close(&w);
    return 0;
}

static void am_try_src(Dsi *a, uint32_t src);

static void am_src(Dsi *a, uint32_t method, uint32_t src)
{
    struct DsiBuf b;

    memset(&b, 0, sizeof(b));
    db_u32(&b, src);
    db_u32(&b, 1);
    printf("probe: AM method %u src=0x%X sink=1\n", method, src);
    dsi_send(a, DSI_REQTYPE_REQUEST, method, &b);
}

static int cmd_am(void)
{
    Dsi a;

    memset(&a, 0, sizeof(a));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed — rx path still unproven\n");
        return 1;
    }
    printf("probe: AM canary — expect rx extra2=0xC0000001 sources\n");
    wait_s(3);
    dsi_close(&a);
    return 0;
}

static int cmd_amsweep(void)
{
    /* Idle catalog: 0xD, 0x1, 0x7, 0x6.
     * Dump TUI also requests 0x0C. Live 0x1-focus released 0x4 and 0x1E.
     * WPRing persistency 0x16/0x80/0x5F. 0x18 after HighSync 0x36. */
    static const uint32_t kSrc[] = {
        0x0Du, 0x0Cu, 0x04u, 0x1Eu, 0x01u, 0x07u, 0x06u,
        0x16u, 0x80u, 0x5Fu, 0x18u
    };
    Dsi a;
    unsigned i;

    memset(&a, 0, sizeof(a));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed\n");
        return 1;
    }
    wait_s(1);
    printf("probe: amsweep requestFocus+makeAudible+release, 1 s each\n");
    for (i = 0; i < sizeof(kSrc) / sizeof(kSrc[0]) && g_run; i++) {
        g_am_note = 0;
        g_am_note_src = 0;
        g_am_note_b = 0;
        g_am_note_c = 0;
        am_src(&a, 2, kSrc[i]);
        usleep(200000);
        am_src(&a, 4, kSrc[i]);
        usleep(800000);
        printf("probe: amsweep src=0x%X last extra2=0x%08X src=0x%x sink=%u extra=%u%s\n",
               kSrc[i], g_am_note, g_am_note_src, g_am_note_b, g_am_note_c,
               g_am_note == 0x80000003u || g_am_note == 0x80000004u ?
               " GRANT" : "");
        am_src(&a, 3, kSrc[i]);
        usleep(200000);
    }
    wait_s(1);
    dsi_close(&a);
    return 0;
}

/*
 * OEM FUN_084003a0 "[Au]Registering Remote Source %i with AudioManagement."
 * AM method 0 = CDMMAudioManagementProxy FUN_08840db0 registerSource.
 * Wire FUN_0809006a + type-2 FUN_080902fd:
 *   uint32 srcId, uint32 connType=2, CHBString "WPRing", uint8 flag=1
 * Table DAT_08c373ac: WPRing 0x16 / 0x80 / 0x5F. Silent — no WavePlayer.
 */
static void am_reg_remote(Dsi *a, uint32_t src)
{
    struct DsiBuf b;

    memset(&b, 0, sizeof(b));
    db_u32(&b, src);
    db_u32(&b, 2u);
    db_chb(&b, "WPRing");
    db_u8(&b, 1);
    printf("probe: AM method 0 registerSource src=0x%X type=2 'WPRing' flag=1 (%u bytes)\n",
           src, b.n);
    dsi_send(a, DSI_REQTYPE_REQUEST, 0, &b);
}

static int cmd_amreg(void)
{
    Dsi a;

    memset(&a, 0, sizeof(a));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed\n");
        return 1;
    }
    wait_s(1);
    printf("probe: AM method 0 registerSource 0x16 then focus (silent, no wav)\n");
    am_reg_remote(&a, 0x16u);
    wait_s(1);
    am_try_src(&a, 0x16u);
    wait_s(1);
    dsi_close(&a);
    return 0;
}

static int cmd_waveam(uint32_t src)
{
    Dsi a, w;

    if (src == 0)
        src = 0x16u;
    memset(&a, 0, sizeof(a));
    memset(&w, 0, sizeof(w));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed\n");
        return 1;
    }
    wait_s(1);
    /* Live amreg: registerSource 0x16 then focus GRANT, then WavePlayer. */
    if (src == 0x16u)
        am_reg_remote(&a, src);
    usleep(200000);
    am_src(&a, 2, src);
    usleep(100000);
    am_src(&a, 4, src);
    wait_s(1);
    if (dsi_open_vers(&w, "WAVE", "WPRing.DMMWavePlayer") != 0) {
        printf("probe: WavePlayer attach failed\n");
        am_src(&a, 3, src);
        dsi_close(&a);
        return 1;
    }
    wave_cfg_path(&w, WAV_PATH);
    wait_s(1);
    printf("probe: listen 900 ms — AM 0x%X + type2 '%s'\n", src, WAV_PATH);
    wave_cmd(&w, 0);
    usleep(900000);
    wave_cmd(&w, 1);
    usleep(200000);
    dsi_close(&w);
    am_src(&a, 3, src);
    usleep(100000);
    dsi_close(&a);
    return 0;
}

static int cmd_wavepath(const char *path)
{
    Dsi a, w;

    if (!path || !path[0])
        path = WAV_PATH;
    memset(&a, 0, sizeof(a));
    memset(&w, 0, sizeof(w));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed\n");
        return 1;
    }
    wait_s(1);
    am_reg_remote(&a, 0x16u);
    usleep(200000);
    am_src(&a, 2, 0x16u);
    usleep(100000);
    am_src(&a, 4, 0x16u);
    wait_s(1);
    if (dsi_open_vers(&w, "WAVE", "WPRing.DMMWavePlayer") != 0) {
        printf("probe: WavePlayer attach failed\n");
        am_src(&a, 3, 0x16u);
        dsi_close(&a);
        return 1;
    }
    wave_cfg_path(&w, path);
    wait_s(1);
    printf("probe: listen 900 ms — AM 0x16 + type2 '%s'\n", path);
    wave_cmd(&w, 0);
    usleep(900000);
    wave_cmd(&w, 1);
    usleep(200000);
    dsi_close(&w);
    am_src(&a, 3, 0x16u);
    usleep(100000);
    dsi_close(&a);
    return 0;
}

static int cmd_sine(void)
{
    Dsi s;
    struct DsiBuf a;

    memset(&s, 0, sizeof(s));
    if (dsi_open_vers(&s, "SINE", "PSineWaveGenerator.DMMNBTSineWaveGenerator") != 0) {
        printf("probe: PSineWaveGenerator attach failed\n");
        return 1;
    }
    /* FUN_0821fef2: uint16 id (2..0x13), uint8 wave (1..0x13), pad, uint16
     * speaker mask. FUN_0816766a(0) => 0x3F (all channels). 1000 was not Hz. */
    memset(&a, 0, sizeof(a));
    db_u16(&a, 2);
    a.p[a.n++] = 1;
    a.p[a.n++] = 0;
    db_u16(&a, 0x3F);
    printf("probe: Sine method 0 start id=2 wave=1 speakers=0x3F\n");
    dsi_send(&s, DSI_REQTYPE_REQUEST, 0, &a);
    printf("probe: listen 5 s\n");
    wait_s(5);
    printf("probe: Sine method 1 stop (STEUERN_SINUSGENERATOR_AUS)\n");
    dsi_send(&s, DSI_REQTYPE_REQUEST, 1, NULL);
    wait_s(1);
    dsi_close(&s);
    return 0;
}

static void am_try_src(Dsi *a, uint32_t src)
{
    g_am_note = 0;
    g_am_note_src = 0;
    g_am_note_b = 0;
    g_am_note_c = 0;
    am_src(a, 2, src);
    usleep(200000);
    am_src(a, 4, src);
    usleep(800000);
    printf("probe: asrc src=0x%X last extra2=0x%08X src=0x%x sink=%u extra=%u%s\n",
           src, g_am_note, g_am_note_src, g_am_note_b, g_am_note_c,
           g_am_note == 0x80000003u || g_am_note == 0x80000004u ? " GRANT" : "");
    am_src(a, 3, src);
    usleep(200000);
}

static void asrc_reqalloc(Dsi *s, uint32_t srcnr, uint32_t net, uint32_t subnet)
{
    struct DsiBuf b;

    /* CDMMAudioSourceRequestEvent method 0 = SSBC::DSrc::reqAlloc.
     * FUN_0808cf7c: uint32 srcNr, uint32 NetType, uint32 SubNetID, variant tag.
     * srcNr 1 and 2 exist on this HU (got 0x80000000). NetType=1 came back as
     * extra type-3 0x43 / 0xF0 (respSrcInit StatusInfo, not a grant). Idle AM
     * catalog field a=0, so retry NetType 0. variant 0 = empty extra. Silent. */
    memset(&b, 0, sizeof(b));
    db_u32(&b, srcnr);
    db_u32(&b, net);
    db_u32(&b, subnet);
    db_u32(&b, 0);
    printf("probe: ASRC method 0 reqAlloc srcNr=%u NetType=%u SubNet=%u extra=0\n",
           srcnr, net, subnet);
    dsi_send(s, DSI_REQTYPE_REQUEST, 0, &b);
}

static int cmd_asrc(void)
{
    static const uint32_t kTry[][3] = {
        { 1u, 0u, 0u },
        { 1u, 0u, 1u },
        { 2u, 0u, 1u },
        { 1u, 2u, 1u }
    };
    static const uint32_t kSrc[] = { 0x43u, 0xF0u, 0x16u, 0x80u };
    Dsi a, s;
    unsigned i;

    memset(&a, 0, sizeof(a));
    memset(&s, 0, sizeof(s));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed\n");
        return 1;
    }
    wait_s(1);
    if (dsi_open(&s, "ASRC", "WPRing.DMMAudioSource", 2, 0) != 0) {
        printf("probe: WPRing.DMMAudioSource 2.0 attach failed\n");
        dsi_close(&a);
        return 1;
    }
    printf("probe: ASRC reqAlloc NetType=0 (catalog a=0), then AM-focus echo ids\n");
    wait_s(1);
    for (i = 0; i < sizeof(kTry) / sizeof(kTry[0]) && g_run; i++) {
        asrc_reqalloc(&s, kTry[i][0], kTry[i][1], kTry[i][2]);
        wait_s(2);
    }
    printf("probe: retry AM 0x43/0xF0 (echo extra) and persistency 0x16/0x80\n");
    for (i = 0; i < sizeof(kSrc) / sizeof(kSrc[0]) && g_run; i++)
        am_try_src(&a, kSrc[i]);
    wait_s(1);
    dsi_close(&s);
    dsi_close(&a);
    return 0;
}

static void route_alloc(Dsi *r, uint32_t src, uint32_t net, uint32_t subnet,
                        const uint8_t *buf, uint32_t bufn)
{
    struct DsiBuf b;

    /* AudioRouter.DMMRouting 2.1 method 0. FUN_080945c5 / FUN_08092e52:
     * srcID, NetType, SubNetID, bandwidth, extra variant, CHBBuffer.
     * WPRing reqAlloc(srcNr=1, net=2) already reached this path; extra_tag=1
     * buf 00 01 was StatusInfo, AM catalog unchanged. Ask Router with
     * persistency srcID 0x16 directly. Silent. */
    memset(&b, 0, sizeof(b));
    db_u32(&b, src);
    db_u32(&b, net);
    db_u32(&b, subnet);
    db_u32(&b, 0);
    db_u32(&b, 0);
    db_u32(&b, bufn);
    if (buf && bufn) {
        memcpy(b.p + b.n, buf, bufn);
        b.n += bufn;
        db_align(&b, 4);
    }
    printf("probe: ROUTE method 0 srcID=0x%X net=%u subnet=%u bw=0 extra=0 buf n=%u",
           src, net, subnet, bufn);
    if (bufn)
        printf(" %02X %02X", buf[0], bufn > 1 ? buf[1] : 0);
    printf("\n");
    dsi_send(r, DSI_REQTYPE_REQUEST, 0, &b);
}

static int cmd_route(void)
{
    static const uint8_t kSt[2] = { 0x00, 0x01 };
    Dsi a, r;

    memset(&a, 0, sizeof(a));
    memset(&r, 0, sizeof(r));
    if (dsi_open(&a, "AM", "AudioManagement.DMMAudioManagement", 1, 0) != 0) {
        printf("probe: AM attach failed\n");
        return 1;
    }
    wait_s(1);
    if (dsi_open(&r, "ROUTE", "AudioRouter.DMMRouting", 2, 1) != 0) {
        printf("probe: DMMRouting 2.1 failed, trying catalog\n");
        if (dsi_open_vers(&r, "ROUTE", "AudioRouter.DMMRouting") != 0) {
            printf("probe: AudioRouter.DMMRouting attach failed\n");
            dsi_close(&a);
            return 1;
        }
    }
    /* CPTelAudioPhoneSourceDevConfig DAT_08a7b8d0 INCLUDE rows:
     * srcNr 1→srcID 0x6F, 2→0x43, 3→0x0B. WavePlayer persistency 0x16
     * is the AM focus id, not this table. Router Stat=1 on 0x16. */
    printf("probe: ROUTE method 0 table srcID 0x6F/0x43/0x0B NetType=2\n");
    wait_s(1);
    route_alloc(&r, 0x6Fu, 2u, 1u, NULL, 0);
    wait_s(2);
    route_alloc(&r, 0x43u, 2u, 1u, NULL, 0);
    wait_s(2);
    route_alloc(&r, 0x0Bu, 2u, 1u, NULL, 0);
    wait_s(2);
    route_alloc(&r, 0x6Fu, 2u, 1u, kSt, 2);
    wait_s(2);
    printf("probe: AM-focus table srcIDs after ROUTE\n");
    am_try_src(&a, 0x6Fu);
    am_try_src(&a, 0x43u);
    am_try_src(&a, 0x0Bu);
    wait_s(1);
    dsi_close(&r);
    dsi_close(&a);
    return 0;
}

static void usage(void)
{
    printf("chime_probe — OEM-held mix, not speeduntrap\n");
    printf("  list              SBAttach catalog (Speech / Jingle / Wave / CM)\n");
    printf("  am                AM 1.0 canary — must dump 0xC0000001\n");
    printf("  amsweep           silent: focus catalog + TUI/hidden + persistency ids\n");
    printf("  amreg             silent: AM method 0 registerSource(0x16, WPRing)\n");
    printf("  asrc              silent: DMMAudioSource method 0 reqAlloc, then 0x16/0x80/0x5F\n");
    printf("  route             silent: AudioRouter.DMMRouting 2.1 method 0 table srcIDs\n");
    printf("  jingle            LOUD OEM klangzeichen — skip\n");
    printf("  wave              LOUD OEM sample ids — skip\n");
    printf("  waveam [src]      AM focus then /fs/sda0/radar/chime.wav (~900 ms)\n");
    printf("  wavepath [file]   AM 0x16 + type2 (default chime.wav, ~900 ms)\n");
    printf("  sine              LOUD 1 kHz — skip\n");
    printf("Leave HmiMain3D running. Copy to /fs/sda0/chime_probe\n");
}

int main(int argc, char **argv)
{
    const char *cmd;

    signal(SIGINT, on_sig);
    setvbuf(stdout, NULL, _IONBF, 0);
    cmd = (argc > 1) ? argv[1] : "list";
    printf("==========================================================\n");
    printf("  chime_probe  %s\n", cmd);
    printf("  OEM nav owns mix via SpeechPrompter play-state.\n");
    printf("  This process cannot be that object. Probe public DSI.\n");
    printf("==========================================================\n");
    if (strcmp(cmd, "list") == 0)
        return cmd_list();
    if (strcmp(cmd, "am") == 0)
        return cmd_am();
    if (strcmp(cmd, "amsweep") == 0)
        return cmd_amsweep();
    if (strcmp(cmd, "amreg") == 0)
        return cmd_amreg();
    if (strcmp(cmd, "asrc") == 0)
        return cmd_asrc();
    if (strcmp(cmd, "route") == 0)
        return cmd_route();
    if (strcmp(cmd, "jingle") == 0)
        return cmd_jingle(argc > 2 ? (unsigned)strtoul(argv[2], NULL, 0) : 0);
    if (strcmp(cmd, "wave") == 0)
        return cmd_wave(argc > 2 ? argv[2] : WAV_PATH);
    if (strcmp(cmd, "waveam") == 0)
        return cmd_waveam(argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) : 0x16u);
    if (strcmp(cmd, "wavepath") == 0)
        return cmd_wavepath(argc > 2 ? argv[2] : WAV_PATH);
    if (strcmp(cmd, "sine") == 0)
        return cmd_sine();
    usage();
    return 1;
}
