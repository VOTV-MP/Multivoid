// coop/voice/speaker_tap.cpp -- see coop/voice/speaker_tap.h.

#include "coop/voice/speaker_tap.h"

#include "coop/voice/echo_canceller.h"

#include "ue_wrap/core/log.h"

#include <cstring>

#include <miniaudio.h>

namespace coop::voice {

bool SpeakerTap::Start(const std::string& device, EchoCanceller& to) {
    Stop();
    auto* ctx = new ma_context();
    if (ma_context_init(nullptr, 0, nullptr, ctx) != MA_SUCCESS) {
        delete ctx;
        return false;
    }
    context_ = ctx;

    ma_device_id chosenId{};
    bool haveId = false;
    ma_device_info* outs = nullptr;
    ma_uint32 outCount = 0;
    if (!device.empty() && ma_context_get_devices(ctx, &outs, &outCount, nullptr, nullptr) == MA_SUCCESS)
        for (ma_uint32 i = 0; i < outCount && !haveId; ++i)
            if (std::strstr(outs[i].name, device.c_str())) {
                chosenId = outs[i].id;
                haveId = true;
            }

    ma_device_config dc = ma_device_config_init(ma_device_type_loopback);
    dc.capture.format = ma_format_f32;
    dc.capture.channels = 2;
    dc.sampleRate = 48000;
    dc.dataCallback = [](ma_device* d, void*, const void* in, ma_uint32 n) {
        if (in) static_cast<EchoCanceller*>(d->pUserData)->Reference(static_cast<const float*>(in), static_cast<int>(n));
    };
    dc.pUserData = &to;
    if (haveId) dc.capture.pDeviceID = &chosenId;

    auto* dev = new ma_device();
    const ma_result opened = ma_device_init(ctx, &dc, dev);
    if (opened != MA_SUCCESS) {
        UE_LOGW("speaker_tap: the output cannot be listened to (%s)", ma_result_description(opened));
        delete dev;
        Stop();
        return false;
    }
    device_ = dev;
    const ma_result started = ma_device_start(dev);
    if (started != MA_SUCCESS) {
        UE_LOGW("speaker_tap: the output's recording did not start (%s)", ma_result_description(started));
        Stop();
        return false;
    }
    return true;
}

void SpeakerTap::Stop() {
    if (device_) {
        auto* dev = static_cast<ma_device*>(device_);
        ma_device_uninit(dev);  // joins the callback
        delete dev;
        device_ = nullptr;
    }
    if (context_) {
        auto* ctx = static_cast<ma_context*>(context_);
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
    }
}

}  // namespace coop::voice
