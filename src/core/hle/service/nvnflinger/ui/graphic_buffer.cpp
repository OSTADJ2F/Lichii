// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-License-Identifier: GPL-3.0-or-later

#include <map>

#include "common/logging.h"
#include "common/settings.h"
#include "core/file_sys/patch_manager.h"
#include "core/hle/service/nvdrv/core/nvmap.h"
#include "core/hle/service/nvnflinger/ui/graphic_buffer.h"
#include "video_core/host_float_window.h"

namespace Service::android {

static NvGraphicBuffer GetBuffer(std::shared_ptr<NvGraphicBuffer>& buffer) {
    if (buffer) {
        return *buffer;
    } else {
        return {};
    }
}

GraphicBuffer::GraphicBuffer(u32 width_, u32 height_, PixelFormat format_, u32 usage_)
    : NvGraphicBuffer(width_, height_, format_, usage_), m_nvmap(nullptr) {}

GraphicBuffer::GraphicBuffer(Service::Nvidia::NvCore::NvMap& nvmap,
                             std::shared_ptr<NvGraphicBuffer> buffer)
    : NvGraphicBuffer(GetBuffer(buffer)), m_nvmap(std::addressof(nvmap)) {
    if (this->BufferId() > 0) {
        m_nvmap->DuplicateHandle(this->BufferId(), true);
        m_nvmap->PinHandle(this->BufferId(), false);
        namespace Window = VideoCore::HostFloatWindow;
        const u64 program_id = Settings::GetCurrentProgramID();
        const auto addons = Settings::values.disabled_addons.find(program_id);
        const bool gate = addons != Settings::values.disabled_addons.end() &&
                          Window::IsEnabled(program_id, addons->second,
                                            FileSys::EnabledAddonKey(Window::AddonName));
        Window::Registry::Instance().SetGate(gate);
        if (gate && Window::IsWindowSize(Width(), Height()) &&
            (Format() == PixelFormat::Rgba8888 || Format() == PixelFormat::Rgbx8888)) {
            m_window_address = m_nvmap->GetHandleAddress(BufferId()) + Offset();
            if (m_window_address != 0 &&
                Window::Registry::Instance().Add({m_window_address, Width(), Height()})) {
                LOG_INFO(Service_Nvnflinger,
                         "RenoDX window buffer: address={:#x}, {}x{}, guest format RGBA8, host "
                         "image will be RGBA16F",
                         m_window_address, Width(), Height());
            }
        }
    }
}

GraphicBuffer::~GraphicBuffer() {
    if (m_window_address != 0) {
        VideoCore::HostFloatWindow::Registry::Instance().Remove(m_window_address);
    }
    if (m_nvmap != nullptr && this->BufferId() > 0) {
        m_nvmap->UnpinHandle(this->BufferId());
        m_nvmap->FreeHandle(this->BufferId(), true);
    }
}

} // namespace Service::android
