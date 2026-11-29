// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "lichii/configuration/configure_starfox_graphics.h"

#include <cmath>
#include <memory>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace SFG = FileSys::StarFoxGraphics;

namespace {

QString ToQString(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

/// How a cvar value reads in the tab (toggles as On/Off, choices by name).
QString DisplayValue(const SFG::Setting& setting, double value) {
    switch (setting.kind) {
    case SFG::Kind::Toggle:
        return ((value != 0) != setting.inverted) ? QObject::tr("On") : QObject::tr("Off");
    case SFG::Kind::Choice:
        for (const auto& option : setting.options) {
            if (option.value == static_cast<int>(std::lround(value))) {
                return ToQString(option.name);
            }
        }
        return QString::number(value);
    case SFG::Kind::Integer:
    case SFG::Kind::Decimal: {
        QString text = QString::number(value, 'f', setting.decimals);
        if (!setting.unit.empty()) {
            text += QLatin1Char(' ') + ToQString(setting.unit);
        }
        return text;
    }
    }
    return {};
}

QString DefaultText(const SFG::Setting& setting) {
    if (!setting.game_value) {
        return QObject::tr("Game default");
    }
    return QObject::tr("Game default (%1)").arg(DisplayValue(setting, *setting.game_value));
}

} // namespace

ConfigureStarFoxGraphics::ConfigureStarFoxGraphics(QWidget* parent) : QWidget(parent) {
    auto* const layout = new QVBoxLayout(this);

    auto* const intro = new QLabel(
        tr("Star Fox's own engine graphics settings. Each one starts at the game's Switch 2 "
           "value; only the ones you change are passed to the game, through its settings file. "
           "Changes take effect the next time the game starts. Hover a setting for details."),
        this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* const header = new QHBoxLayout;
    changed_count = new QLabel(this);
    header->addWidget(changed_count);
    header->addStretch();
    auto* const reset_all = new QPushButton(tr("Reset all to game defaults"), this);
    connect(reset_all, &QPushButton::clicked, this, &ConfigureStarFoxGraphics::ResetAll);
    header->addWidget(reset_all);
    layout->addLayout(header);

    const auto catalog = SFG::Catalog();
    rows.reserve(catalog.size());
    QGroupBox* group = nullptr;
    QGridLayout* grid = nullptr;
    std::string_view section;
    for (const SFG::Setting& setting : catalog) {
        if (group == nullptr || setting.section != section) {
            section = setting.section;
            group = new QGroupBox(ToQString(section), this);
            grid = new QGridLayout(group);
            grid->setColumnStretch(0, 3);
            grid->setColumnStretch(1, 2);
            layout->addWidget(group);
        }
        Row& row = rows.emplace_back();
        row.setting = &setting;
        row.label = new QLabel(ToQString(setting.name), group);
        const QString tooltip = QStringLiteral("%1\n\n%2: %3")
                                    .arg(ToQString(setting.description), tr("Game setting"),
                                         ToQString(setting.key));
        row.label->setToolTip(tooltip);
        QWidget* const control = MakeControl(row);
        control->setParent(group);
        control->setToolTip(tooltip);
        row.reset = new QToolButton(group);
        row.reset->setText(QStringLiteral("↺"));
        row.reset->setToolTip(tr("Back to the game's value"));
        row.reset->setAutoRaise(true);

        const int line = grid->rowCount();
        grid->addWidget(row.label, line, 0);
        grid->addWidget(control, line, 1);
        grid->addWidget(row.reset, line, 2);

        const std::size_t index = rows.size() - 1;
        connect(row.reset, &QToolButton::clicked, this, [this, index] {
            rows[index].set(std::nullopt);
            UpdateRow(rows[index]);
        });
    }
    layout->addStretch();

    const auto stored = SFG::Load();
    for (Row& row : rows) {
        const auto it = stored.find(row.setting->key);
        row.set(it != stored.end() ? std::optional{it->second} : std::nullopt);
        UpdateRow(row);
    }
}

QWidget* ConfigureStarFoxGraphics::MakeControl(Row& row) {
    const SFG::Setting& setting = *row.setting;
    const std::size_t index = rows.size() - 1;
    const auto changed = [this, index] { UpdateRow(rows[index]); };

    if (setting.kind == SFG::Kind::Toggle || setting.kind == SFG::Kind::Choice) {
        auto* const box = new QComboBox;
        box->addItem(DefaultText(setting));
        if (setting.kind == SFG::Kind::Toggle) {
            // Items hold the cvar value, so inverted toggles still read On/Off.
            box->addItem(tr("On"), setting.inverted ? 0.0 : 1.0);
            box->addItem(tr("Off"), setting.inverted ? 1.0 : 0.0);
        } else {
            for (const auto& option : setting.options) {
                box->addItem(ToQString(option.name), static_cast<double>(option.value));
            }
        }
        row.get = [box]() -> std::optional<double> {
            if (box->currentIndex() <= 0) {
                return std::nullopt;
            }
            return box->currentData().toDouble();
        };
        row.set = [box](std::optional<double> value) {
            const int found = value ? box->findData(*value) : -1;
            box->setCurrentIndex(found > 0 ? found : 0);
        };
        connect(box, &QComboBox::currentIndexChanged, this, changed);
        return box;
    }

    // Numbers: one step below the range shows "Game default".
    auto* const spin = new QDoubleSpinBox;
    const double below = setting.min - setting.step;
    spin->setDecimals(setting.decimals);
    spin->setRange(below, setting.max);
    spin->setSingleStep(setting.step);
    spin->setSpecialValueText(DefaultText(setting));
    spin->setKeyboardTracking(false);
    spin->setAccelerated(true);
    if (!setting.unit.empty()) {
        spin->setSuffix(QLatin1Char(' ') + ToQString(setting.unit));
    }
    const auto is_default = [spin, below] { return spin->value() <= below + 1e-9; };
    row.get = [spin, is_default, &setting]() -> std::optional<double> {
        if (is_default()) {
            return std::nullopt;
        }
        return setting.kind == SFG::Kind::Integer ? std::round(spin->value()) : spin->value();
    };
    row.set = [spin, below](std::optional<double> value) { spin->setValue(value ? *value : below); };
    // Stepping up from "Game default" starts at the game's value rather than the minimum.
    auto last = std::make_shared<double>(below);
    connect(spin, &QDoubleSpinBox::valueChanged, this, [spin, below, last, &setting, changed](double v) {
        const bool from_default = *last <= below + 1e-9;
        *last = v;
        if (from_default && setting.game_value && std::abs(v - setting.min) < 1e-9 &&
            std::abs(*setting.game_value - setting.min) > 1e-9) {
            spin->setValue(*setting.game_value);
            return;
        }
        changed();
    });
    return spin;
}

void ConfigureStarFoxGraphics::UpdateRow(const Row& row) {
    const auto value = row.get();
    // A value equal to the game's own is still written: the game's value may differ per platform
    // or mode, and the user chose it explicitly.
    const bool overridden = value.has_value();
    QFont font = row.label->font();
    font.setBold(overridden);
    row.label->setFont(font);
    row.reset->setEnabled(overridden);

    int count = 0;
    for (const Row& other : rows) {
        if (other.get && other.get()) {
            ++count;
        }
    }
    changed_count->setText(count == 0 ? tr("All settings at game defaults.")
                                      : tr("%n setting(s) changed (shown in bold).", "", count));
}

void ConfigureStarFoxGraphics::ResetAll() {
    for (Row& row : rows) {
        row.set(std::nullopt);
    }
    for (const Row& row : rows) {
        UpdateRow(row);
    }
}

void ConfigureStarFoxGraphics::ApplyConfiguration() {
    SFG::Values values;
    for (const Row& row : rows) {
        if (const auto value = row.get()) {
            values.emplace(std::string{row.setting->key}, *value);
        }
    }
    if (!SFG::Save(values)) {
        QMessageBox::warning(this, tr("Star Fox Graphics"),
                             tr("Could not save the settings to %1.")
                                 .arg(QString::fromStdU16String(SFG::StoragePath().u16string())));
    }
}
