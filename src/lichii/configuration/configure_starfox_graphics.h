// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <optional>
#include <vector>

#include <QWidget>

#include "core/file_sys/starfox_graphics.h"

class QLabel;
class QToolButton;

/// The "Star Fox Graphics" tab of Star Fox's properties: the game's own engine graphics settings.
/// Every setting starts at "Game default"; only changed ones are written for the game.
class ConfigureStarFoxGraphics : public QWidget {
    Q_OBJECT

public:
    explicit ConfigureStarFoxGraphics(QWidget* parent = nullptr);

    void ApplyConfiguration();

private:
    struct Row {
        const FileSys::StarFoxGraphics::Setting* setting;
        QLabel* label;
        QToolButton* reset;
        /// The cvar value chosen in the control, or nothing for "Game default".
        std::function<std::optional<double>()> get;
        std::function<void(std::optional<double>)> set;
    };

    QWidget* MakeControl(Row& row);
    void UpdateRow(const Row& row);
    void ResetAll();

    std::vector<Row> rows;
    QLabel* changed_count{};
};
