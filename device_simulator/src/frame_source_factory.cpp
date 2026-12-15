#include "device_simulator/frame_source_factory.h"

#include "device_simulator/camera_source.h"
#include "device_simulator/virtual_source.h"

namespace devsim {

std::unique_ptr<IFrameSource> FrameSourceFactory::createSource(const SourceConfig& cfg,
                                                               QObject* parent)
{
    if (cfg.type == monitor::SourceType::Camera) {
        return std::make_unique<CameraSource>(cfg.deviceId, cfg.channel, cfg.fps, parent);
    }
    // Virtual 及尚未实现的 File 源均回退虚拟源兜底。
    return std::make_unique<VirtualSource>(cfg.deviceId, cfg.channel, cfg.fps, parent);
}

} // namespace devsim
