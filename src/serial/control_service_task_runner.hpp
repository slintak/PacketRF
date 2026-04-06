#pragma once

#include "serial/control_service.hpp"
#include "system/task_health.hpp"

namespace prf::serial {

/// Task runner that keeps one serial control transport active.
class ControlServiceTaskRunner final {
public:
    ControlServiceTaskRunner(
        ControlService& service,
        prf::system::ITaskHeartbeatSink* task_heartbeat_sink = nullptr,
        prf::system::TaskHealthTaskId task_id = prf::system::TaskHealthTaskId::Control
    );

    [[noreturn]] void run();

private:
    ControlService& service_;
    prf::system::ITaskHeartbeatSink* task_heartbeat_sink_ = nullptr;
    prf::system::TaskHealthTaskId task_id_ = prf::system::TaskHealthTaskId::Control;
};

}  // namespace prf::serial
