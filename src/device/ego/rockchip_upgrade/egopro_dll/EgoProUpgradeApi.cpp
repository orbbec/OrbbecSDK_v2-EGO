// Copyright (c) Orbbec Inc. All Rights Reserved.
// Licensed under the MIT License.
//
// EgoPro RockUSB upgrade - implementation.
//
// Reuses the Rockchip upgrade-tool source (CRKImage / CRKScan / CRKUsbComm /
// CRKDevice / CRKUpgrade) to flash a full update.img onto an EgoPro device that
// is in RockUSB download mode. The RK source is MIT-licensed and compiled into
// the SDK, which calls this entry through the C ABI in EgoProUpgradeApi.h.
//
// Flow (mirrors the upstream "UF" command):
//   scan -> pick 0x2207/0x350E -> load image -> open comm -> create device ->
//   build the standard upgrade step-set -> Run(). The device is enumerated in
//   LOADER state (bcdUSB bit0 == 1), so CRKUpgrade::Run() automatically skips
//   the MASKROM-only steps via its (uiSupport & UsbType) filter.
//
// VALIDATION NOTES (must be confirmed by compiling against the RK tree and by
// flashing real hardware before production use):
//   [V1] Step-set: CreateUpgradeStep() is the full firmware flow. If the EgoPro
//        should only rewrite partitions (no IDBlock/loader rewrite), switch to
//        CreateDownloadImageStep().
//   [V2] Device type: the scanner reports RKNONE_DEVICE for 0x2207; the real
//        chip type is taken from the image header (CRKImage::SupportDevice).
//   [V3] Cancel is best-effort: the RK API has no mid-transfer abort, so a
//        cancel request is only honored between callbacks.
#include "EgoProUpgradeApi.h"

#include "RKImage.h"
#include "RKDevice.h"
#include "RKUpgrade.h"
#include "logger/Logger.hpp"
#ifdef _WIN32
#include "os\\win\\RKScan.h"
#include "os\\win\\RKComm.h"
#elif __APPLE__
#include "os/mac/RKScan.h"
#include "os/mac/RKComm.h"
#else
#include "os/linux/RKScan.h"
#include "os/linux/RKComm.h"
#endif

#include <string>

namespace {
const uint_16 EGOPRO_VID = 0x2207;
const uint_16 EGOPRO_PID     = 0x350E;
const uint_16 UMI_FINGER_PID = 0x110F;

// Single upgrade at a time; the SDK serializes update calls per device.
egopro_progress_cb  g_cb     = NULL;
void               *g_user   = NULL;
const volatile int *g_cancel = NULL;

void emit(int percent, const char *message) {
    if(g_cb) {
        g_cb(percent, message, g_user);
    }
}

bool cancelled() {
    return g_cancel != NULL && *g_cancel != 0;
}

const char *upgradePromptName(ENUM_UPGRADE_PROMPT prompt) {
    switch(prompt) {
    case TESTDEVICE_START: return "TESTDEVICE_START";
    case TESTDEVICE_FAIL: return "TESTDEVICE_FAIL";
    case TESTDEVICE_PASS: return "TESTDEVICE_PASS";
    case CHECKCHIP_START: return "CHECKCHIP_START";
    case CHECKCHIP_FAIL: return "CHECKCHIP_FAIL";
    case CHECKCHIP_PASS: return "CHECKCHIP_PASS";
    case GETFLASHINFO_START: return "GETFLASHINFO_START";
    case GETFLASHINFO_FAIL: return "GETFLASHINFO_FAIL";
    case GETFLASHINFO_PASS: return "GETFLASHINFO_PASS";
    case PREPAREIDB_START: return "PREPAREIDB_START";
    case PREPAREIDB_FAIL: return "PREPAREIDB_FAIL";
    case PREPAREIDB_PASS: return "PREPAREIDB_PASS";
    case WAITLOADER_START: return "WAITLOADER_START";
    case WAITLOADER_FAIL: return "WAITLOADER_FAIL";
    case WAITLOADER_PASS: return "WAITLOADER_PASS";
    case DOWNLOADIDBLOCK_START: return "DOWNLOADIDBLOCK_START";
    case DOWNLOADIDBLOCK_FAIL: return "DOWNLOADIDBLOCK_FAIL";
    case DOWNLOADIDBLOCK_PASS: return "DOWNLOADIDBLOCK_PASS";
    case DOWNLOADIMAGE_START: return "DOWNLOADIMAGE_START";
    case DOWNLOADIMAGE_FAIL: return "DOWNLOADIMAGE_FAIL";
    case DOWNLOADIMAGE_PASS: return "DOWNLOADIMAGE_PASS";
    case RESETDEVICE_START: return "RESETDEVICE_START";
    case RESETDEVICE_FAIL: return "RESETDEVICE_FAIL";
    case RESETDEVICE_PASS: return "RESETDEVICE_PASS";
    default: return "UNKNOWN";
    }
}

bool isFailedPrompt(ENUM_UPGRADE_PROMPT prompt) {
    switch(prompt) {
    case TESTDEVICE_FAIL:
    case CHECKCHIP_FAIL:
    case GETFLASHINFO_FAIL:
    case PREPAREIDB_FAIL:
    case WAITLOADER_FAIL:
    case DOWNLOADIDBLOCK_FAIL:
    case DOWNLOADIMAGE_FAIL:
    case RESETDEVICE_FAIL:
        return true;
    default:
        return false;
    }
}

// UpgradeStepPromptCB: coarse step transitions.
void stepPrompt(uint_32 /*layer*/, ENUM_UPGRADE_PROMPT prompt, uint_32 /*old*/) {
    if(isFailedPrompt(prompt)) {
        LOG_ERROR("EgoPro RockUSB upgrade step failed: {} (prompt={})", upgradePromptName(prompt), static_cast<int>(prompt));
    }
    switch(prompt) {
    case DOWNLOADIMAGE_START:
        emit(1, "Downloading image...");
        break;
    case DOWNLOADIMAGE_PASS:
        emit(100, "Image download complete");
        break;
    case DOWNLOADIMAGE_FAIL:
        emit(0, "Image download failed");
        break;
    case RESETDEVICE_PASS:
        emit(100, "Device reset; rebooting");
        break;
    default:
        break;
    }
}

// ProgressPromptCB: fine-grained transfer progress.
void progressPrompt(uint_32 /*layer*/, ENUM_PROGRESS_PROMPT prompt, long long totalValue, long long currentValue, ENUM_CALL_STEP /*emCall*/) {
    if(prompt == DOWNLOADIMAGE_PROGRESS && totalValue > 0) {
        int percent = static_cast<int>(currentValue * 100 / totalValue);
        if(percent < 0) {
            percent = 0;
        }
        if(percent > 100) {
            percent = 100;
        }
        emit(percent, "Downloading image...");
    }
}
}  // namespace

extern "C" EGOPRO_API int egopro_rk_upgrade_file(const char *image_path, egopro_progress_cb cb, void *user, const volatile int *cancel_flag) {
    g_cb     = cb;
    g_user   = user;
    g_cancel = cancel_flag;

    if(image_path == NULL) {
        return -1;
    }

    CRKImage   *image   = NULL;
    CRKScan    *scan    = NULL;
    CRKUsbComm *comm    = NULL;
    CRKDevice  *device  = NULL;
    CRKUpgrade *upgrade = NULL;
    int         result  = -1;

    try {

        // Load the update image. Mirror the upstream "UF" command, which calls
        // ObjectInit(path, false): the whole-image MD5 check is skipped (the RK
        // sample only enables it for the standalone image-verify command).
        image = new CRKImage();
        const int imageInitResult = image->ObjectInit(image_path, false);
        const int imageError      = image->Error;
        if(imageInitResult != 0 || imageError != 0) {
            LOG_ERROR("Failed to load EgoPro RockUSB image: path='{}', ObjectInit result={}, image error={}", image_path, imageInitResult, imageError);
            result = -2;  // bad image
            throw 0;
        }

        // Enumerate all compatible RockUSB devices. Keep this log because an
        // upgrade invocation may coexist with both EgoPro and UMI boot devices.
        scan = new CRKScan();
        scan->Search(RKUSB_MASKROM | RKUSB_LOADER);

        STRUCT_RKDEVICE_DESC desc;
        bool                 found = false;
        const int            deviceCount = scan->DEVICE_COUNTS;
        for(int i = 0; i < deviceCount; ++i) {
            STRUCT_RKDEVICE_DESC d;
            if(!scan->GetDevice(d, i)) {
                LOG_WARN("Failed to read RockUSB scan candidate at index {}", i);
                continue;
            }
            if(d.usVid == EGOPRO_VID && (d.usPid == EGOPRO_PID || d.usPid == UMI_FINGER_PID)) {
                LOG_INFO("RockUSB upgrade candidate: index={}, vid={}, pid={}, serial='{}', path='{}', location={}", i, d.usVid, d.usPid,
                         d.strSerial, d.strDevPath, d.uiLocationID);
                // Preserve the original first-match behavior, while continuing
                // the scan so diagnostics reveal every competing candidate.
                if(!found) {
                    desc  = d;
                    found = true;
                }
            }
        }
        if(!found) {
            LOG_ERROR("No compatible EgoPro/UMI RockUSB device found among {} scanned device(s)", deviceCount);
            result = -3;  // device not present
            throw 0;
        }
        LOG_INFO("RockUSB upgrade selected device: vid={}, pid={}, serial='{}', path='{}', location={}", desc.usVid, desc.usPid, desc.strSerial,
                 desc.strDevPath, desc.uiLocationID);

        // [V2] The scanner cannot resolve the chip for 0x2207; take it from the image.
        desc.emDeviceType = image->SupportDevice;

        if(cancelled()) {
            result = -9;
            throw 0;
        }

        // Open the RockUSB transport (PIPE00/PIPE01 via rockusb.sys on Windows).
        bool commOk = false;
        comm        = new CRKUsbComm(desc, NULL, commOk);
        if(!commOk) {
            result = -4;  // transport open failed
            throw 0;
        }

        device = CDeviceFactory::CreateDevice(desc);
        if(device == NULL) {
            result = -5;  // unsupported device type
            throw 0;
        }
        device->SetObject(image, comm, NULL);
        // Match the packet-affecting device tuning the RK sample's
        // upgrade_firmware() applies (main.cpp UF path). These mirror the RK
        // tool's default globals; setting them explicitly keeps the wire
        // traffic identical to `rk_upgrade_sample UF <img>` and avoids relying
        // on constructor defaults (m_bUsb3Transfer in particular is left
        // uninitialized by the vendored CRKDevice constructor).
        device->RemallocDisk   = false;             // g_bRemallocDisk
        device->MiscModifyFlag = MISC_MODIFY_NONE;  // MISC_MODIFY_NONE
        // EgoPro Loader accepts writes but does not provide reliable LBA
        // read-back data. Use the upgrade tool's built-in no-check mode
        // (matches the sample's g_bReadCheckOff default of true); RockUSB write
        // commands remain checked through their transport status.
        device->NoCheckMode   = true;   // g_bReadCheckOff (default true)
        device->IDBCheckMode  = false;  // g_bCloseCheckIDB
        device->NorSingleIDB  = false;  // g_bNorSingleIDB
        device->ForceDataBand = 0;      // g_uiForceBand
        device->Usb3Transfer  = false;  // g_bUsb3Transfer

        // g_bUsbDriver4m: the RK sample enables 4M USB transfer when the Windows
        // rockusb driver is >= 5.13 (non-Windows always enables it). Replicate
        // that here so the TEST_UNIT_READY sub-code (0xF7 vs 0x00) sent at the
        // start of DownloadImage matches the sample byte-for-byte.
#ifdef _WIN32
        uint_32 drvMajor = 0, drvMinor = 0;
        device->UsbDriver4M = CRKScan::GetRockusbDriverVer(drvMajor, drvMinor) && ((drvMajor > 5) || (drvMajor == 5 && drvMinor >= 13));
#else
        device->UsbDriver4M = true;
#endif
        device->CallBackPointer = progressPrompt;

        // [V1] Standard full-firmware step-set; MASKROM-only steps are filtered
        // out by Run() because the device is in LOADER state.
        RK_UPGRADE_SET steps;
        if(!CRKUpgrade::CreateUpgradeStep(desc.emDeviceType, steps)) {
            result = -6;  // could not build steps for this chip
            throw 0;
        }

        upgrade                  = new CRKUpgrade(steps, WF_UPGRADE);
        upgrade->CallBackPointer = stepPrompt;
        if(!upgrade->SetObject(device, scan)) {
            result = -7;
            throw 0;
        }

        if(upgrade->Run()) {
            result = 0;
        }
        else {
            LOG_ERROR("RockUSB upgrade failed for selected device: vid={}, pid={}, serial='{}', path='{}', location={}, deviceError={}", desc.usVid,
                      desc.usPid, desc.strSerial, desc.strDevPath, desc.uiLocationID, device->GetError());
            result = -8;
        }
    }
    catch(...) {
        // result already carries the specific error code.
    }

    if(upgrade != NULL) {
        // CRKUpgrade owns the device and scan after SetObject(). The device in
        // turn owns the communication object supplied through SetObject().
        // Do not free any of these again after deleting upgrade.
        delete upgrade;
        upgrade = NULL;
        device  = NULL;
        scan    = NULL;
        comm    = NULL;
    }
    else {
        // Failures before CRKUpgrade takes ownership still need local cleanup.
        if(device != NULL) {
            CDeviceFactory::FreeDevice(device);
            device = NULL;
            comm   = NULL;
        }
        else {
            delete comm;
            comm = NULL;
        }
        delete scan;
        scan = NULL;
    }
    delete image;

    g_cb     = NULL;
    g_user   = NULL;
    g_cancel = NULL;
    return result;
}
