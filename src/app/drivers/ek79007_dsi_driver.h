#pragma once

#include "mipi_dsi_driver.h"

class EK79007_DSI_Driver : public MipiDsiDriver {
protected:
    const mipi_dsi_init_cmd_t* getInitCommands() const override;
    size_t getInitCommandCount() const override;
    const char* getLogTag() const override;
    MipiDsiTimingConfig getTimingConfig() const override;
};
