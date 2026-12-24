#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <string.h>
#include <libproc.h>
#include <inttypes.h>
#include <stdio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/hidsystem/IOHIDEventSystemClient.h>
#endif

int32_t bt_disk_counters(unsigned char *out, size_t len) {
#ifdef __APPLE__
    io_iterator_t iter;
    if (IOServiceGetMatchingServices(kIOMainPortDefault,
        IOServiceMatching("IOMediaBSDClient"), &iter) != KERN_SUCCESS) return 0;
    size_t n = 0;
    io_service_t drive;
    while ((drive = IOIteratorNext(iter)) != 0) {
        io_registry_entry_t volume = IO_OBJECT_NULL;
        IORegistryEntryGetParentEntry(drive, kIOServicePlane, &volume);
        IOObjectRelease(drive);
        if (!volume) continue;
        CFMutableDictionaryRef props = NULL;
        IORegistryEntryCreateCFProperties(volume, &props, kCFAllocatorDefault, 0);
        IOObjectRelease(volume);
        if (!props) continue;
        CFTypeRef name = CFDictionaryGetValue(props, CFSTR("BSD Name"));
        CFTypeRef stats = CFDictionaryGetValue(props, CFSTR("Statistics"));
        if (name && CFGetTypeID(name) == CFStringGetTypeID() &&
            stats && CFGetTypeID(stats) == CFDictionaryGetTypeID()) {
            char bsd[32];
            CFTypeRef r = CFDictionaryGetValue(stats, CFSTR("Bytes read from block device"));
            CFTypeRef w = CFDictionaryGetValue(stats, CFSTR("Bytes written to block device"));
            int64_t read = 0, written = 0;
            if (r && CFGetTypeID(r) == CFNumberGetTypeID()) CFNumberGetValue(r, kCFNumberSInt64Type, &read);
            if (w && CFGetTypeID(w) == CFNumberGetTypeID()) CFNumberGetValue(w, kCFNumberSInt64Type, &written);
            if ((r || w) && read >= 0 && written >= 0 &&
                CFStringGetCString(name, bsd, sizeof(bsd), kCFStringEncodingASCII)) {
                int size = snprintf((char *)out + n, len - n, "%s %" PRId64 " %" PRId64 "\n", bsd, read, written);
                if (size < 0 || (size_t)size >= len - n) {
                    CFRelease(props);
                    break;
                }
                n += (size_t)size;
            }
        }
        CFRelease(props);
    }
    IOObjectRelease(iter);
    return (int32_t)n;
#else
    (void)out;
    (void)len;
    return 0;
#endif
}

int32_t bt_load_average(double *out, size_t len) {
#if defined(__APPLE__) || defined(__linux__)
    if (len < 3) return 0;
    return getloadavg(out, 3);
#else
    (void)out;
    (void)len;
    return 0;
#endif
}

int32_t bt_proc_name(uint32_t pid, unsigned char *buf, size_t len, uint64_t *num, size_t count) {
#ifdef __APPLE__
    if (len == 0 || len > UINT32_MAX) return 0;
    struct proc_taskinfo task;
    if (count > 0 && proc_pidinfo((int)pid, PROC_PIDTASKINFO, 0, &task, sizeof(task)) == sizeof(task))
        num[0] = (uint64_t)task.pti_threadnum;
    if (proc_name((int)pid, buf, (uint32_t)len) <= 0) return 0;
    return (int32_t)strnlen((const char *)buf, len);
#else
    (void)pid;
    (void)buf;
    (void)len;
    (void)num;
    (void)count;
    return 0;
#endif
}

#if defined(__APPLE__) && defined(__aarch64__)
/* Read-only HID temperature events, using the same Apple Silicon service as
   btop's src/osx/sensors.cpp (Copyright 2021 Aristocratos, Apache 2.0). */
typedef struct __IOHIDEvent *BTEvent;
typedef struct __IOHIDServiceClient *BTService;
extern IOHIDEventSystemClientRef IOHIDEventSystemClientCreate(CFAllocatorRef);
extern int IOHIDEventSystemClientSetMatching(IOHIDEventSystemClientRef, CFDictionaryRef);
extern BTEvent IOHIDServiceClientCopyEvent(BTService, int64_t, int32_t, int64_t);
extern CFTypeRef IOHIDServiceClientCopyProperty(BTService, CFStringRef);
extern double IOHIDEventGetFloatValue(BTEvent, int32_t);
#endif

int32_t bt_cpu_temperature(void) {
#if defined(__APPLE__) && defined(__aarch64__)
    int32_t page = 0xff00, usage = 5;
    const void *keys[] = { CFSTR("PrimaryUsagePage"), CFSTR("PrimaryUsage") };
    CFNumberRef p = CFNumberCreate(NULL, kCFNumberSInt32Type, &page);
    CFNumberRef u = CFNumberCreate(NULL, kCFNumberSInt32Type, &usage);
    const void *values[] = { p, u };
    CFDictionaryRef match = p && u ? CFDictionaryCreate(NULL, keys, values, 2,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks) : NULL;
    if (p) CFRelease(p);
    if (u) CFRelease(u);
    if (!match) return 0;
    IOHIDEventSystemClientRef client = IOHIDEventSystemClientCreate(NULL);
    if (!client) {
        CFRelease(match);
        return 0;
    }
    IOHIDEventSystemClientSetMatching(client, match);
    CFArrayRef services = IOHIDEventSystemClientCopyServices(client);
    double totals[3] = {0};
    unsigned counts[3] = {0};
    if (services) {
        for (CFIndex i = 0, n = CFArrayGetCount(services); i < n; ++i) {
            BTService service = (BTService)CFArrayGetValueAtIndex(services, i);
            if (!service) continue;
            CFTypeRef name = IOHIDServiceClientCopyProperty(service, CFSTR("Product"));
            if (!name) continue;
            int group = -1;
            if (CFGetTypeID(name) == CFStringGetTypeID()) {
                if (CFStringHasPrefix(name, CFSTR("eACC")) || CFStringHasPrefix(name, CFSTR("pACC"))) group = 0;
                else if (CFStringHasPrefix(name, CFSTR("PMU tdie"))) group = 1;
                else if (CFStringHasPrefix(name, CFSTR("SOC MTR Temp Sensor"))) group = 2;
            }
            CFRelease(name);
            if (group < 0) continue;
            BTEvent event = IOHIDServiceClientCopyEvent(service, 15, 0, 0);
            if (!event) continue;
            double temp = IOHIDEventGetFloatValue(event, 15 << 16);
            CFRelease(event);
            if (temp > 0 && temp < 150) { totals[group] += temp; counts[group]++; }
        }
        CFRelease(services);
    }
    CFRelease(client);
    CFRelease(match);
    for (int group = 0; group < 3; ++group) {
        if (counts[group]) return (int32_t)(totals[group] / counts[group] + 0.5);
    }
#endif
    return 0;
}

/* Expose raw Mach counters through a fixed-width ABI. Sampling policy and
   counter arithmetic belong to the Blood collector. */
int32_t bt_mach_stats(uint64_t *out, size_t len) {
#ifdef __APPLE__
    if (len < 14) return 0;
    int32_t flags = 0;
    mach_port_t host = mach_host_self();
    host_cpu_load_info_data_t cpu;
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(host, HOST_CPU_LOAD_INFO, (host_info_t)&cpu, &count) == KERN_SUCCESS) {
        out[0] = cpu.cpu_ticks[CPU_STATE_USER];
        out[1] = cpu.cpu_ticks[CPU_STATE_NICE];
        out[2] = cpu.cpu_ticks[CPU_STATE_SYSTEM];
        out[3] = cpu.cpu_ticks[CPU_STATE_IDLE];
        flags |= 1;
    }
    vm_statistics64_data_t vm;
    count = HOST_VM_INFO64_COUNT;
    uint64_t total;
    size_t size = sizeof(total);
    long page = sysconf(_SC_PAGESIZE);
    if (page > 0 && sysctlbyname("hw.memsize", &total, &size, NULL, 0) == 0 &&
        host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS) {
        out[4] = total;
        out[5] = (uint64_t)vm.active_count * page;
        out[6] = (uint64_t)vm.wire_count * page;
        out[7] = (uint64_t)vm.compressor_page_count * page;
        out[12] = (uint64_t)vm.free_count * page;
        out[13] = (uint64_t)vm.external_page_count * page;
        flags |= 2;
    }
    struct xsw_usage swap;
    size = sizeof(swap);
    if (sysctlbyname("vm.swapusage", &swap, &size, NULL, 0) == 0) {
        out[8] = swap.xsu_total;
        out[9] = swap.xsu_used;
        flags |= 4;
    }
    struct timeval boot;
    size = sizeof(boot);
    time_t now = time(NULL);
    if (sysctlbyname("kern.boottime", &boot, &size, NULL, 0) == 0 && now >= boot.tv_sec) {
        out[10] = (uint64_t)(now - boot.tv_sec);
    }
    processor_info_array_t cores;
    natural_t ncores;
    count = 0;
    if (host_processor_info(host, PROCESSOR_CPU_LOAD_INFO, &ncores, &cores, &count) == KERN_SUCCESS) {
        size_t n = count / CPU_STATE_MAX;
        if (n > ncores) n = ncores;
        if (n > (len - 14) / 2) n = (len - 14) / 2;
        for (size_t i = 0; i < n; ++i) {
            const integer_t *c = cores + i * CPU_STATE_MAX;
            out[14 + i * 2] = (uint64_t)(uint32_t)c[CPU_STATE_USER] + (uint32_t)c[CPU_STATE_NICE] +
                              (uint32_t)c[CPU_STATE_SYSTEM] + (uint32_t)c[CPU_STATE_IDLE];
            out[15 + i * 2] = (uint32_t)c[CPU_STATE_IDLE];
        }
        out[11] = n;
        vm_deallocate(mach_task_self(), (vm_address_t)cores, (vm_size_t)count * sizeof(*cores));
    }
    mach_port_deallocate(mach_task_self(), host);
    return flags;
#else
    (void)out;
    (void)len;
    return 0;
#endif
}
