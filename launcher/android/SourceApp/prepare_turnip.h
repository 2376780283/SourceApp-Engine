#pragma once

// SourceApp Android DXVK/Freedreno prototype gate. Included by launcher/android/main.cpp.
#include <SDL_system.h>
#include <SDL_vulkan.h>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <vulkan/vulkan_core.h>
#include <adrenotools/driver.h>

#include <cstdlib>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <string>
#include <vector>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <limits.h>
#include <sys/system_properties.h>

namespace sourceapp_turnip {
inline char gDiagnosticPath[PATH_MAX] = {};

inline void SetDiagnosticPathFromDataDir() {
    const char *dataDir = std::getenv("APP_DATA_PATH");
    if (!dataDir || dataDir[0] != '/') return;
    std::snprintf(gDiagnosticPath, sizeof(gDiagnosticPath),
                  "%s/files/dxvk/freedreno.log", dataDir);
}

inline void Log(const char *format, ...) {
    char message[768];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (!gDiagnosticPath[0]) return;
    int fd = open(gDiagnosticPath, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd >= 0) {
        dprintf(fd, "[SourceAppVulkan] %s\n", message);
        close(fd);
    } else {
        __android_log_print(ANDROID_LOG_ERROR, "SourceAppVulkan",
            "diagnostic file open failed errno=%d; %s", errno, message);
    }
}

inline std::string NativeLibraryDir() {
    auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    if (!env || env->PushLocalFrame(8) != JNI_OK) return {};
    auto read = [&]() -> std::string {
        auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
        if (!activity || env->ExceptionCheck()) return {};
        jclass activityClass = env->GetObjectClass(activity);
        if (!activityClass) return {};
        jmethodID getInfo = env->GetMethodID(activityClass, "getApplicationInfo",
                                           "()Landroid/content/pm/ApplicationInfo;");
        if (!getInfo) return {};
        jobject info = env->CallObjectMethod(activity, getInfo);
        if (env->ExceptionCheck() || !info) return {};
        jclass infoClass = env->GetObjectClass(info);
        if (!infoClass) return {};
        jfieldID field = env->GetFieldID(infoClass, "nativeLibraryDir", "Ljava/lang/String;");
        if (!field) return {};
        auto path = static_cast<jstring>(env->GetObjectField(info, field));
        if (!path || env->ExceptionCheck()) return {};
        const char *chars = env->GetStringUTFChars(path, nullptr);
        if (!chars) return {};
        std::string result(chars);
        env->ReleaseStringUTFChars(path, chars);
        return result;
    };
    auto path = read();
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return path;
}

inline bool Probe(PFN_vkGetInstanceProcAddr proc) {
    if (!proc) { Log("Turnip probe failed: vkGetInstanceProcAddr missing"); return false; }
    auto create = reinterpret_cast<PFN_vkCreateInstance>(proc(nullptr, "vkCreateInstance"));
    if (!create) { Log("Turnip probe failed: vkCreateInstance missing"); return false; }
    const char *extensions[] = {"VK_KHR_surface", "VK_KHR_android_surface"};
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = 2;
    ci.ppEnabledExtensionNames = extensions;
    VkInstance instance = VK_NULL_HANDLE;
    VkResult result = create(&ci, nullptr, &instance);
    if (result != VK_SUCCESS) { Log("Turnip probe vkCreateInstance failed VkResult=%d", int(result)); return false; }
    auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(proc(instance, "vkDestroyInstance"));
    auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(proc(instance, "vkEnumeratePhysicalDevices"));
    auto properties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(proc(instance, "vkGetPhysicalDeviceProperties2"));
    bool turnip = false;
    uint32_t count = 0;
    if (!destroy || !enumerate || !properties) {
        Log("Turnip probe failed: Vulkan instance functions missing");
    } else if (enumerate(instance, &count, nullptr) != VK_SUCCESS || count != 1) {
        Log("Turnip probe failed: physical-device enumeration count=%u", count);
    } else {
        VkPhysicalDevice deviceHandle = VK_NULL_HANDLE;
        if (enumerate(instance, &count, &deviceHandle) == VK_SUCCESS && count == 1) {
            VkPhysicalDeviceDriverProperties driver{};
            driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
            VkPhysicalDeviceProperties2 device{};
            device.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            device.pNext = &driver;
            properties(deviceHandle, &device);
            Log("Turnip probe GPU: %s driver=%s driverID=%u api=%u.%u.%u",
                device.properties.deviceName, driver.driverName, unsigned(driver.driverID),
                VK_VERSION_MAJOR(device.properties.apiVersion), VK_VERSION_MINOR(device.properties.apiVersion),
                VK_VERSION_PATCH(device.properties.apiVersion));
            turnip = driver.driverID == VK_DRIVER_ID_MESA_TURNIP &&
                     device.properties.vendorID == 0x5143 &&
                     device.properties.apiVersion >= VK_API_VERSION_1_1;
        }
    }
    if (destroy) destroy(instance, nullptr);
    return turnip;
}

inline bool Prepare() {
    SetDiagnosticPathFromDataDir();
    const char *backend = std::getenv("SRCENG_RENDER_BACKEND");
    const char *request = std::getenv("SRCENG_VULKAN_PROTOTYPE");
    if (!backend || std::strcmp(backend, "dxvk")) { Log("Turnip skipped: backend is GLES"); return true; }
    if (!request || std::strcmp(request, "turnip")) { Log("Turnip not requested; using System Vulkan"); return true; }
    Log("Turnip requested; checking System Vulkan GPU gate");
    auto fail = [](const char *stage) { Log("Turnip requested but failed at stage=%s", stage); return false; };
    auto *systemVulkan = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!systemVulkan) { Log("Turnip not opened: System Vulkan loader unavailable; leaving engine on System Vulkan"); return true; }
    auto systemGetProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(systemVulkan, "vkGetInstanceProcAddr"));
    auto systemCreate = systemGetProc ? reinterpret_cast<PFN_vkCreateInstance>(systemGetProc(VK_NULL_HANDLE, "vkCreateInstance")) : nullptr;
    uint32_t systemCount = 0;
    bool matchingAdreno = false;
    if (systemCreate) {
        VkApplicationInfo app{}; app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO; app.apiVersion = VK_API_VERSION_1_1;
        VkInstanceCreateInfo ci{}; ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO; ci.pApplicationInfo = &app;
        VkInstance instance = VK_NULL_HANDLE;
        if (systemCreate(&ci, nullptr, &instance) == VK_SUCCESS) {
            auto enumerate = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(systemGetProc(instance, "vkEnumeratePhysicalDevices"));
            auto getProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(systemGetProc(instance, "vkGetPhysicalDeviceProperties"));
            if (enumerate && getProperties && enumerate(instance, &systemCount, nullptr) == VK_SUCCESS && systemCount == 1) {
                VkPhysicalDevice device = VK_NULL_HANDLE;
                if (enumerate(instance, &systemCount, &device) == VK_SUCCESS && systemCount == 1) {
                    VkPhysicalDeviceProperties props{}; getProperties(device, &props);
                    matchingAdreno = props.vendorID == 0x5143 && props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU &&
                                     std::strncmp(props.deviceName, "Adreno", 6) == 0 &&
                                     (props.deviceName[6] == ' ' || props.deviceName[6] == '\0');
                    Log("System GPU: %s vendor=0x%x deviceID=0x%x api=%u.%u.%u", props.deviceName,
                        props.vendorID, props.deviceID, VK_VERSION_MAJOR(props.apiVersion),
                        VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion));
                }
            }
            auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(systemGetProc(instance, "vkDestroyInstance"));
            if (destroy) destroy(instance, nullptr);
        }
    }
    dlclose(systemVulkan);
    if (!matchingAdreno) { Log("Turnip not opened: GPU gate did not identify one Qualcomm Adreno integrated GPU; using System Vulkan"); return true; }
    Log("System Adreno GPU gate passed; checking custom loader prerequisites");
    auto dir = NativeLibraryDir();
    if (dir.empty() || dir.front() != '/') return fail("native-library-dir");
    dir += '/';
    auto *sdl = dlopen("libSDL2.so", RTLD_NOW | RTLD_NOLOAD);
    if (!sdl) return fail("active-sdl");
    auto sdlLoader = reinterpret_cast<decltype(&SDL_Vulkan_GetVkGetInstanceProcAddr)>(dlsym(sdl, "SDL_Vulkan_GetVkGetInstanceProcAddr"));
    auto installLoader = reinterpret_cast<int (*)(void *)>(dlsym(sdl, "SDL_SourceApp_SetVulkanLoaderV1"));
    dlclose(sdl);
    if (!installLoader || sdlLoader != &SDL_Vulkan_GetVkGetInstanceProcAddr) return fail("sdl-abi");
    auto tools = dlopen((dir + "libadrenotools.so").c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!tools) return fail("adrenotools-library");
    auto openLoader = reinterpret_cast<decltype(&adrenotools_open_libvulkan)>(dlsym(tools, "adrenotools_open_libvulkan"));
    if (!openLoader) return fail("adrenotools-entry");
    Log("Turnip open attempt: libvulkan_freedreno.so");
    auto loader = openLoader(RTLD_NOW | RTLD_LOCAL, ADRENOTOOLS_DRIVER_CUSTOM, nullptr,
                             dir.c_str(), dir.c_str(), "libvulkan_freedreno.so", nullptr, nullptr);
    if (!loader) return fail("open-loader");
    Log("adrenotools opened custom Vulkan loader");
    auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
    if (!Probe(getProc)) return fail("probe-turnip");
    if (installLoader(loader) != 0) return fail("install-sdl-loader");
    Log("Turnip probe passed; loader installed into SDL");
    return true;
}
} // namespace sourceapp_turnip
