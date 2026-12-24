#include <stddef.h>
#include <stdint.h>

#ifdef __APPLE__
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <inttypes.h>
#include <libproc.h>
#include <mach/mach_time.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/route.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>

/* Positive lengths count bytes, -1 means unavailable, -2 means output
   buffer too small; the caller retries with a larger buffer or falls back. */
static void clean_column(char *s) {
    for (; *s; ++s) {
        if (*s == '\n' || *s == '\r' || *s == '\t') *s = ' ';
    }
}

int32_t bt_processes(unsigned char *out, size_t cap) {
    int mib[] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0 };
    size_t size;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || !size) return -1;
    struct kinfo_proc *list = NULL;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        size += 32 * sizeof(*list);
        list = malloc(size);
        if (!list) return -1;
        if (sysctl(mib, 4, list, &size, NULL, 0) == 0) break;
        int failed = errno;
        free(list);
        list = NULL;
        if (failed != ENOMEM) return -1;
        size *= 2;
    }
    if (!list) return -1;
    mach_timebase_info_data_t timebase = {0};
    mach_timebase_info(&timebase);
    const uint64_t epoch = (uint64_t)time(NULL);
    size_t used = 0;
    for (size_t i = 0; i < size / sizeof(*list); ++i) {
        const struct kinfo_proc *p = list + i;
        const pid_t pid = p->kp_proc.p_pid;
        if (pid <= 0) continue;
        const struct timeval start = p->kp_proc.p_starttime;
        struct proc_taskallinfo all = {0};
        const int got = proc_pidinfo(pid, PROC_PIDTASKALLINFO, 0, &all, sizeof(all));
        /* Verify identity if the PID disappeared and was reused between calls. */
        const int valid = got == sizeof(all) &&
            all.pbsd.pbi_start_tvsec == (uint64_t)start.tv_sec &&
            all.pbsd.pbi_start_tvusec == (uint64_t)start.tv_usec;
        char name[2 * MAXCOMLEN + 1] = {0};
        if (valid && all.pbsd.pbi_name[0]) {
            memcpy(name, all.pbsd.pbi_name, sizeof(all.pbsd.pbi_name));
        } else {
            memcpy(name, p->kp_proc.p_comm, sizeof(p->kp_proc.p_comm));
        }
        clean_column(name);
        if (!name[0]) strcpy(name, "?");
        const uint64_t born = (uint64_t)start.tv_sec * 1000000 + (uint64_t)start.tv_usec;
        const uint64_t ticks = valid ? all.ptinfo.pti_total_user + all.ptinfo.pti_total_system : 0;
        const uint64_t runtime = timebase.denom
            ? (uint64_t)((__uint128_t)ticks * timebase.numer / timebase.denom) : 0;
        const uint64_t rss = valid ? all.ptinfo.pti_resident_size : 0;
        const int threads = valid ? all.ptinfo.pti_threadnum : 0;
        const unsigned cpu = (unsigned)((uint64_t)p->kp_proc.p_pctcpu * 1000 / FSCALE);
        int n = snprintf((char *)out + used, cap - used,
            "%d %d %u %" PRIu64 " %u %u %d %" PRIu64 " %" PRIu64 " %" PRIu64 " %s\n",
            pid, p->kp_eproc.e_ppid, cpu, rss, (unsigned)p->kp_eproc.e_ucred.cr_uid,
            (unsigned)(unsigned char)p->kp_proc.p_stat, threads > 0 ? threads : 0, born, runtime,
            epoch > (uint64_t)start.tv_sec ? epoch - (uint64_t)start.tv_sec : 0, name);
        if (n < 0 || (size_t)n >= cap - used) {
            free(list);
            return -2;
        }
        used += (size_t)n;
    }
    free(list);
    return (int32_t)used;
}

int32_t bt_command(uint32_t pid, unsigned char *out, size_t cap, unsigned char *scratch, size_t scratch_cap) {
    int mib[] = { CTL_KERN, KERN_PROCARGS2, (int)pid };
    size_t size = scratch_cap;
    int argc;
    if (sysctl(mib, 3, scratch, &size, NULL, 0) != 0 || size <= sizeof(argc)) return 0;
    memcpy(&argc, scratch, sizeof(argc));
    const unsigned char *p = scratch + sizeof(argc);
    const unsigned char *end = scratch + size;
    /* Skip the executable path and its padding. Stop after argc, never at envp. */
    const unsigned char *zero = memchr(p, 0, end - p);
    if (!zero || argc <= 0) return 0;
    p = zero + 1;
    while (p < end && !*p) ++p;
    size_t used = 0;
    while (argc-- > 0 && p < end && used < cap) {
        zero = memchr(p, 0, end - p);
        if (!zero) break;
        /* An empty leading argument is ambiguous with kernel padding. Do not
           print assignment-shaped entries if an argv list runs into envp. */
        const unsigned char *key = p;
        for (; key < zero && ((*key >= 'a' && *key <= 'z') || (*key >= 'A' && *key <= 'Z') ||
            (*key >= '0' && *key <= '9') || *key == '_'); ++key) {}
        if (key > p && key < zero && *key == '=') break;
        if (used) out[used++] = ' ';
        size_t count = (size_t)(zero - p);
        if (count > cap - used) count = cap - used;
        memcpy(out + used, p, count);
        used += count;
        p = zero + 1;
    }
    return (int32_t)used;
}

int32_t bt_username(uint32_t uid, unsigned char *out, size_t cap) {
    struct passwd *pw = getpwuid((uid_t)uid);
    if (!pw || !pw->pw_name) return 0;
    const size_t n = strnlen(pw->pw_name, cap);
    memcpy(out, pw->pw_name, n);
    return (int32_t)n;
}

int32_t bt_cpu_name(unsigned char *out, size_t cap) {
    size_t len = cap;
    if (sysctlbyname("machdep.cpu.brand_string", out, &len, NULL, 0) != 0 || !len) return 0;
    return (int32_t)strnlen((const char *)out, len);
}

int32_t bt_filesystems(unsigned char *out, size_t cap) {
    struct statfs *mounts = NULL;
    int count = getmntinfo(&mounts, MNT_NOWAIT);
    if (count < 1) return -1;
    size_t used = 0;
    for (int i = 0; i < count; ++i) {
        const struct statfs *m = &mounts[i];
        if (!(m->f_flags & MNT_LOCAL) || !strncmp(m->f_mntonname, "/dev", 4)) continue;
        struct statfs fresh;
        if (statfs(m->f_mntonname, &fresh) == 0) m = &fresh;
        if (!m->f_blocks || !m->f_bsize) continue;
        const uint64_t total = (uint64_t)m->f_blocks;
        const uint64_t free_blocks = (uint64_t)m->f_bfree;
        const uint64_t used_blocks = total >= free_blocks ? total - free_blocks : 0;
        const uint64_t avail = (int64_t)m->f_bavail > 0 ? (uint64_t)m->f_bavail : 0;
        int n = snprintf((char *)out + used, cap - used, "%s %" PRIu64 " %" PRIu64 " %" PRIu64 " - %s\n",
            m->f_mntfromname, total * m->f_bsize / 1024, used_blocks * m->f_bsize / 1024,
            avail * m->f_bsize / 1024, m->f_mntonname);
        if (n < 0 || (size_t)n >= cap - used) return -2;
        used += (size_t)n;
    }
    return (int32_t)used;
}

int32_t bt_network(unsigned char *out, size_t cap) {
    int mib[] = { CTL_NET, PF_ROUTE, 0, 0, NET_RT_IFLIST2, 0 };
    size_t size;
    if (sysctl(mib, 6, NULL, &size, NULL, 0) != 0 || !size) return -1;
    unsigned char *data = malloc(size);
    if (!data) return -1;
    if (sysctl(mib, 6, data, &size, NULL, 0) != 0) {
        free(data);
        return -1;
    }
    struct ifaddrs *addresses = NULL;
    getifaddrs(&addresses);
    size_t used = 0;
    int32_t result = 0;
    for (size_t pos = 0; size - pos >= sizeof(struct rt_msghdr);) {
        const unsigned char *message = data + pos;
        uint16_t n;
        memcpy(&n, message, sizeof(n));
        if (!n || n > size - pos) break;
        pos += n;
        if (message[offsetof(struct rt_msghdr, rtm_type)] != RTM_IFINFO2 ||
            n < sizeof(struct if_msghdr2) + offsetof(struct sockaddr_dl, sdl_data)) continue;
        struct if_msghdr2 info;
        memcpy(&info, message, sizeof(info));
        if (!(info.ifm_flags & IFF_UP)) continue;
        const unsigned char *link = message + sizeof(info);
        const size_t name_len = link[offsetof(struct sockaddr_dl, sdl_nlen)];
        char name[IF_NAMESIZE];
        if (link[offsetof(struct sockaddr_dl, sdl_family)] != AF_LINK || !name_len || name_len >= sizeof(name) ||
            n < sizeof(info) + offsetof(struct sockaddr_dl, sdl_data) + name_len) continue;
        memcpy(name, link + offsetof(struct sockaddr_dl, sdl_data), name_len);
        name[name_len] = '\0';
        char ip[INET_ADDRSTRLEN] = "-";
        for (struct ifaddrs *a = addresses; a; a = a->ifa_next) {
            if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || strcmp(a->ifa_name, name)) continue;
            const struct sockaddr_in *address = (const void *)a->ifa_addr;
            inet_ntop(AF_INET, &address->sin_addr, ip, sizeof(ip));
            break;
        }
        int written = snprintf((char *)out + used, cap - used, "%s %" PRIu64 " %" PRIu64 " %s\n",
            name, (uint64_t)info.ifm_data.ifi_ibytes, (uint64_t)info.ifm_data.ifi_obytes, ip);
        if (written < 0 || (size_t)written >= cap - used) { result = -2; break; }
        used += (size_t)written;
    }
    if (addresses) freeifaddrs(addresses);
    free(data);
    return result ? result : (int32_t)used;
}

int32_t bt_battery(uint64_t *out, size_t cap) {
    if (cap < 3) return 0;
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    if (!info) return 0;
    CFArrayRef sources = IOPSCopyPowerSourcesList(info);
    int32_t found = 0;
    if (sources) {
        for (CFIndex i = 0; i < CFArrayGetCount(sources); ++i) {
            CFDictionaryRef d = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(sources, i));
            if (!d) continue;
            CFTypeRef type = CFDictionaryGetValue(d, CFSTR(kIOPSTypeKey));
            if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType))) continue;
            CFNumberRef current = CFDictionaryGetValue(d, CFSTR(kIOPSCurrentCapacityKey));
            CFNumberRef max = CFDictionaryGetValue(d, CFSTR(kIOPSMaxCapacityKey));
            int charge = 0, max_charge = 0, minutes = -1;
            if (!current || !max || !CFNumberGetValue(current, kCFNumberIntType, &charge) ||
                !CFNumberGetValue(max, kCFNumberIntType, &max_charge) || max_charge <= 0 || charge < 0) continue;
            out[0] = (uint64_t)charge * 100 / (uint64_t)max_charge;
            CFTypeRef charging = CFDictionaryGetValue(d, CFSTR(kIOPSIsChargingKey));
            CFTypeRef state = CFDictionaryGetValue(d, CFSTR(kIOPSPowerSourceStateKey));
            out[1] = charging == kCFBooleanTrue ? 1 : state && CFEqual(state, CFSTR(kIOPSBatteryPowerValue)) ? 2 : 0;
            CFNumberRef time = CFDictionaryGetValue(d, out[1] == 1 ? CFSTR(kIOPSTimeToFullChargeKey) : CFSTR(kIOPSTimeToEmptyKey));
            if (time) CFNumberGetValue(time, kCFNumberIntType, &minutes);
            out[2] = minutes < 0 ? 0 : (uint64_t)minutes + 1;
            found = 1;
            break;
        }
        CFRelease(sources);
    }
    CFRelease(info);
    return found;
}
#else
int32_t bt_processes(unsigned char *out, size_t cap) { (void)out; (void)cap; return -1; }
int32_t bt_command(uint32_t pid, unsigned char *out, size_t cap, unsigned char *scratch, size_t scratch_cap) {
    (void)pid; (void)out; (void)cap; (void)scratch; (void)scratch_cap; return 0;
}
int32_t bt_username(uint32_t uid, unsigned char *out, size_t cap) { (void)uid; (void)out; (void)cap; return 0; }
int32_t bt_cpu_name(unsigned char *out, size_t cap) { (void)out; (void)cap; return 0; }
int32_t bt_filesystems(unsigned char *out, size_t cap) { (void)out; (void)cap; return -1; }
int32_t bt_network(unsigned char *out, size_t cap) { (void)out; (void)cap; return -1; }
int32_t bt_battery(uint64_t *out, size_t cap) { (void)out; (void)cap; return 0; }
#endif
