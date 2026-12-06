/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2026 InputLeap Authors
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 */

#include "KeyboardSettingsDialog.h"

#include "inputleap/key_types.h"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QComboBox>
#include <QDialogButtonBox>
#include <algorithm>

#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTableWidget>
#include <QVBoxLayout>

// Shift, Ctrl, Alt, Meta, Super as sent (index = Screen::Modifier).
static const QList<int> s_byName = {0, 1, 2, 3, 4};
// Alt and the Windows key trade places: each lands where the other OS has it.
static const QList<int> s_byPosition = {0, 1, 4, 3, 2};

KeyboardSettingsDialog::KeyboardSettingsDialog(
    QWidget* parent,
    const QList<Screen::Modifier>& modifiers,
    const QMap<QString, QString>& keyMappings) :
    QDialog(parent),
    m_MappingTable(new QTableWidget(this)),
    m_Modifiers(modifiers),
    m_KeyMappings(keyMappings)
{
    setWindowTitle(tr("키보드 설정"));
    resize(600, 640);

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(20, 20, 20, 20);
    mainLayout->setSpacing(12);

    auto* title = new QLabel(tr("키보드"), this);
    title->setObjectName(QStringLiteral("pageTitle"));
    mainLayout->addWidget(title);
    auto* description = new QLabel(
        tr("다른 PC 키보드로 누른 키가 이 화면에 어떤 키로 들어올지 정합니다."), this);
    description->setProperty("secondary", true);
    description->setWordWrap(true);
    mainLayout->addWidget(description);

    auto* modifierGroup = new QGroupBox(tr("보조키 배치"), this);
    auto* modifierGroupLayout = new QVBoxLayout(modifierGroup);
    modifierGroupLayout->setSpacing(8);
    m_ModeGroup = new QButtonGroup(this);
    const auto addMode = [&](Mode mode, const QString& text, const QString& help) {
        auto* radio = new QRadioButton(text, modifierGroup);
        m_ModeGroup->addButton(radio, static_cast<int>(mode));
        connect(radio, &QRadioButton::clicked, this, [this, mode]() { setMode(mode); });
        modifierGroupLayout->addWidget(radio);
        if (!help.isEmpty()) {
            auto* helpLabel = new QLabel(help, modifierGroup);
            helpLabel->setProperty("secondary", true);
            helpLabel->setWordWrap(true);
            helpLabel->setContentsMargins(24, 0, 0, 0);
            modifierGroupLayout->addWidget(helpLabel);
        }
    };
    addMode(Mode::ByPosition, tr("키 위치대로 (추천)"),
            tr("윈도우 Alt ↔ 맥 ⌘ Command, Windows 키 ↔ 맥 ⌥ Option. "
               "자판에서 같은 자리를 누르면 같은 동작이 됩니다."));
    addMode(Mode::ByName, tr("키 이름대로"),
            tr("Alt ↔ ⌥ Option, Windows 키 ↔ ⌘ Command. 이름이 같은 키끼리 연결합니다."));
    addMode(Mode::Custom, tr("직접 설정"), {});

    m_CustomModifiers = new QWidget(modifierGroup);
    auto* modifierLayout = new QGridLayout(m_CustomModifiers);
    modifierLayout->setContentsMargins(24, 4, 0, 0);
    modifierLayout->setHorizontalSpacing(12);
    modifierLayout->addWidget(new QLabel(tr("누른 키"), m_CustomModifiers), 0, 0);
    modifierLayout->addWidget(new QLabel(tr("이 화면에 들어갈 키"), m_CustomModifiers), 0, 1);

    const QStringList modifierNames = {
        tr("Shift"), tr("Ctrl"), tr("Alt (맥: ⌥ Option)"), tr("Meta"),
        tr("Windows 키 (맥: ⌘ Command)"), tr("보내지 않음")
    };
    const QStringList serverModifierNames = {
        tr("Shift"), tr("Ctrl"), tr("Alt (맥: ⌥ Option)"), tr("Meta"),
        tr("Windows 키 (맥: ⌘ Command)")
    };

    for (int i = 0; i < static_cast<int>(m_ModifierBoxes.size()); ++i) {
        modifierLayout->addWidget(new QLabel(serverModifierNames[i], m_CustomModifiers), i + 1, 0);
        auto* combo = new QComboBox(m_CustomModifiers);
        combo->addItems(modifierNames);
        const int current = i < m_Modifiers.size() ? static_cast<int>(m_Modifiers[i]) : i;
        combo->setCurrentIndex(current >= 0 ? current : i);
        m_ModifierBoxes[i] = combo;
        modifierLayout->addWidget(combo, i + 1, 1);
    }
    modifierGroupLayout->addWidget(m_CustomModifiers);
    mainLayout->addWidget(modifierGroup);

    QList<Screen::Modifier> current;
    for (auto* combo : m_ModifierBoxes) {
        current.append(static_cast<Screen::Modifier>(combo->currentIndex()));
    }
    const Mode mode = modeOf(current);
    m_ModeGroup->button(static_cast<int>(mode))->setChecked(true);
    m_CustomModifiers->setVisible(mode == Mode::Custom);

    auto* mappingGroup = new QGroupBox(tr("키 바꾸기"), this);
    auto* mappingLayout = new QVBoxLayout(mappingGroup);
    mappingLayout->setSpacing(8);
    auto* mappingHelp = new QLabel(
        tr("왼쪽 키를 누르면 이 화면에는 오른쪽 키로 들어갑니다."), mappingGroup);
    mappingHelp->setProperty("secondary", true);
    mappingHelp->setWordWrap(true);
    mappingLayout->addWidget(mappingHelp);
    m_MappingTable->setColumnCount(2);
    m_MappingTable->setHorizontalHeaderLabels({tr("누른 키"), tr("이 화면에 들어갈 키")});
    m_MappingTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_MappingTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_MappingTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_MappingTable->verticalHeader()->setVisible(false);
    mappingLayout->addWidget(m_MappingTable);

    auto* mappingButtons = new QHBoxLayout;
    auto* addButton = new QPushButton(tr("추가"), mappingGroup);
    connect(addButton, &QPushButton::clicked, this, [this]() { addMappingRow(); });
    mappingButtons->addWidget(addButton);

    auto* removeButton = new QPushButton(tr("삭제"), mappingGroup);
    connect(removeButton, &QPushButton::clicked, this,
            &KeyboardSettingsDialog::removeSelectedMapping);
    mappingButtons->addWidget(removeButton);

    auto* capsLockButton = new QPushButton(tr("Caps Lock → 맥 한/영 전환(F18)"), mappingGroup);
    capsLockButton->setToolTip(
        tr("윈도우의 Caps Lock 키로 맥의 한/영을 바꾸고 싶을 때 누르세요.\n"
           "맥에서 F18이 한/영 전환 키로 설정되어 있어야 합니다."));
    connect(capsLockButton, &QPushButton::clicked, this,
            &KeyboardSettingsDialog::setCapsLockPreset);
    mappingButtons->addWidget(capsLockButton);
    mappingButtons->addStretch();
    mappingLayout->addLayout(mappingButtons);
    mainLayout->addWidget(mappingGroup, 1);

    for (auto mapping = m_KeyMappings.cbegin(); mapping != m_KeyMappings.cend(); ++mapping) {
        addMappingRow(mapping.key(), mapping.value());
    }

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("확인"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("취소"));
    connect(buttons, &QDialogButtonBox::accepted, this, &KeyboardSettingsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &KeyboardSettingsDialog::reject);
    mainLayout->addWidget(buttons);
}

KeyboardSettingsDialog::Mode KeyboardSettingsDialog::modeOf(
    const QList<Screen::Modifier>& modifiers)
{
    // a fresh Screen lists six entries (up to None) and may hold DefaultMod (= sent as is)
    QList<int> indexes;
    for (int i = 0; i < std::min<int>(modifiers.size(), s_byName.size()); ++i) {
        indexes.append(modifiers[i] == Screen::Modifier::DefaultMod ? i : static_cast<int>(modifiers[i]));
    }
    return indexes == s_byPosition ? Mode::ByPosition
         : indexes == s_byName ? Mode::ByName : Mode::Custom;
}

QList<Screen::Modifier> KeyboardSettingsDialog::preset(Mode mode)
{
    QList<Screen::Modifier> modifiers;
    for (int index : mode == Mode::ByPosition ? s_byPosition : s_byName) {
        modifiers.append(static_cast<Screen::Modifier>(index));
    }
    return modifiers;
}

QString KeyboardSettingsDialog::summary(const QList<Screen::Modifier>& modifiers)
{
    switch (modeOf(modifiers)) {
    case Mode::ByPosition:
        return tr("보조키: 키 위치대로 (Alt ↔ ⌘ Command)");
    case Mode::ByName:
        return tr("보조키: 키 이름대로 (Alt ↔ ⌥ Option)");
    case Mode::Custom:
        break;
    }
    return tr("보조키: 직접 설정");
}

QStringList KeyboardSettingsDialog::availableKeys()
{
    QStringList keys;
    for (int character = 0x21; character <= 0x7e; ++character) {
        keys.append(QString(QChar(character)));
    }
    for (const KeyNameMapEntry* key = kKeyNameMap; key->m_name != nullptr; ++key) {
        keys.append(QString::fromLatin1(key->m_name));
    }
    keys.removeDuplicates();
    keys.sort(Qt::CaseInsensitive);
    return keys;
}

bool KeyboardSettingsDialog::canonicalKey(const QString& text, QString& canonical)
{
    const QString trimmed = text.trimmed();
    KeyID key = kKeyNone;
    for (const KeyNameMapEntry* entry = kKeyNameMap; entry->m_name != nullptr; ++entry) {
        if (trimmed.compare(QString::fromLatin1(entry->m_name), Qt::CaseInsensitive) == 0) {
            key = entry->m_id;
            break;
        }
    }
    if (key == kKeyNone && trimmed.size() == 1) {
        const ushort character = trimmed[0].unicode();
        if (character >= 0x21 && character <= 0x7e) {
            key = character;
        }
    }
    if (key == kKeyNone && trimmed.size() == 6 && trimmed.startsWith(QStringLiteral("\\u"))) {
        bool parsed = false;
        const uint value = trimmed.mid(2).toUInt(&parsed, 16);
        if (parsed && value != 0) {
            key = value;
        }
    }
    if (key == kKeyNone) {
        return false;
    }

    QString keyName;
    for (const KeyNameMapEntry* entry = kKeyNameMap; entry->m_name != nullptr; ++entry) {
        if (entry->m_id == key) {
            keyName = QString::fromLatin1(entry->m_name);
        }
    }
    if (!keyName.isEmpty()) {
        canonical = keyName;
        return true;
    }
    if (key >= 0x21 && key <= 0x7e) {
        canonical = QString(QChar(static_cast<ushort>(key)));
    }
    else {
        canonical = QStringLiteral("\\u%1").arg(key, 4, 16, QChar('0'));
    }
    return true;
}

void KeyboardSettingsDialog::addMappingRow(const QString& source, const QString& destination)
{
    const int row = m_MappingTable->rowCount();
    m_MappingTable->insertRow(row);

    static const QStringList keys = availableKeys();
    for (int column = 0; column < 2; ++column) {
        auto* combo = new QComboBox(m_MappingTable);
        combo->setEditable(true);
        combo->setMaxVisibleItems(20);
        combo->addItems(keys);
        combo->setEditText(column == 0 ? source : destination);
        m_MappingTable->setCellWidget(row, column, combo);
    }
    m_MappingTable->selectRow(row);
}

void KeyboardSettingsDialog::setMode(Mode mode)
{
    m_CustomModifiers->setVisible(mode == Mode::Custom);
    if (mode == Mode::Custom) {
        return;
    }
    const QList<int>& preset = mode == Mode::ByPosition ? s_byPosition : s_byName;
    for (int i = 0; i < static_cast<int>(m_ModifierBoxes.size()); ++i) {
        m_ModifierBoxes[i]->setCurrentIndex(preset[i]);
    }
}

void KeyboardSettingsDialog::removeSelectedMapping()
{
    const int row = m_MappingTable->currentRow();
    if (row >= 0) {
        m_MappingTable->removeRow(row);
    }
}

void KeyboardSettingsDialog::setCapsLockPreset()
{
    for (int row = 0; row < m_MappingTable->rowCount(); ++row) {
        auto* source = qobject_cast<QComboBox*>(m_MappingTable->cellWidget(row, 0));
        QString canonical;
        if (source != nullptr && canonicalKey(source->currentText(), canonical) &&
            canonical == QStringLiteral("CapsLock")) {
            auto* destination = qobject_cast<QComboBox*>(m_MappingTable->cellWidget(row, 1));
            destination->setEditText(QStringLiteral("F18"));
            m_MappingTable->selectRow(row);
            return;
        }
    }
    addMappingRow(QStringLiteral("CapsLock"), QStringLiteral("F18"));
}

void KeyboardSettingsDialog::accept()
{
    QMap<QString, QString> mappings;
    for (int row = 0; row < m_MappingTable->rowCount(); ++row) {
        auto* sourceBox = qobject_cast<QComboBox*>(m_MappingTable->cellWidget(row, 0));
        auto* destinationBox = qobject_cast<QComboBox*>(m_MappingTable->cellWidget(row, 1));
        QString source;
        QString destination;
        if (sourceBox == nullptr || destinationBox == nullptr ||
            !canonicalKey(sourceBox->currentText(), source) ||
            !canonicalKey(destinationBox->currentText(), destination)) {
            QMessageBox::warning(this, tr("키 바꾸기 확인"),
                                 tr("모든 줄에서 누른 키와 들어갈 키를 올바르게 골라 주세요."));
            return;
        }
        if (mappings.contains(source)) {
            QMessageBox::warning(this, tr("키 바꾸기 중복"),
                                 tr("같은 키는 한 번만 바꿀 수 있습니다."));
            return;
        }
        if (source != destination) {
            mappings.insert(source, destination);
        }
    }

    m_Modifiers.clear();
    for (auto* combo : m_ModifierBoxes) {
        m_Modifiers.append(static_cast<Screen::Modifier>(combo->currentIndex()));
    }
    m_KeyMappings = mappings;
    QDialog::accept();
}
