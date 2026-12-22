/*
 * InputLeap -- mouse and keyboard sharing utility
 * Copyright (C) 2012-2016 Symless Ltd.
 * Copyright (C) 2008 Volker Lanz (vl@fidra.de)
 *
 * This package is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * found in the file LICENSE that should have accompanied this file.
 *
 * This package is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "ScreenSettingsDialog.h"
#include "ui_ScreenSettingsDialog.h"

#include "KeyboardSettingsDialog.h"
#include "Screen.h"
#include "ScreenName.h"

#include <QtCore>
#include <QtGui>
#include <QMessageBox>
#include <QPushButton>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
static const QRegularExpression ValidScreenName("[a-z0-9\\._-]{0,255}",
                                                QRegularExpression::CaseInsensitiveOption);
#else
static const QRegExp ValidScreenName("[a-z0-9\\._-]{,255}", Qt::CaseInsensitive);
#endif

static QString check_name_param(QString name)
{
    // after internationalization happens the default name "Unnamed" might
    // be translated with spaces (or other chars). let's replace the spaces
    // with dashes and just give up if that doesn't pass the regexp
    name.replace(' ', '-');
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (ValidScreenName.match(name).isValid())
#else
    if (ValidScreenName.exactMatch(name))
#endif
        return name;
    return "";
}

ScreenSettingsDialog::ScreenSettingsDialog(QWidget* parent, Screen* pScreen) :
    QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint),
    ui_{std::make_unique<Ui::ScreenSettingsDialog>()},
    m_pScreen(pScreen),
    m_KeyMappings(pScreen->keyMappings())
{
    ui_->setupUi(this);
    ui_->m_pButtonBox->button(QDialogButtonBox::Ok)->setText(tr("확인"));
    ui_->m_pButtonBox->button(QDialogButtonBox::Cancel)->setText(tr("취소"));

    ui_->m_pLineEditName->setText(check_name_param(m_pScreen->name()));
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    ui_->m_pLineEditName->setValidator(new QRegularExpressionValidator(ValidScreenName, ui_->m_pLineEditName));
#else
    ui_->m_pLineEditName->setValidator(new QRegExpValidator(ValidScreenName, ui_->m_pLineEditName));
#endif
    ui_->m_pLineEditName->selectAll();

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    ui_->m_pLineEditAlias->setValidator(new QRegularExpressionValidator(ValidScreenName, ui_->m_pLineEditName));
#else
    ui_->m_pLineEditAlias->setValidator(new QRegExpValidator(ValidScreenName, ui_->m_pLineEditName));
#endif

    for (int i = 0; i < m_pScreen->aliases().count(); i++)
        new QListWidgetItem(m_pScreen->aliases()[i], ui_->m_pListAliases);

    for (auto m : {Screen::Modifier::Shift, Screen::Modifier::Ctrl, Screen::Modifier::Alt,
                   Screen::Modifier::Meta, Screen::Modifier::Super}) {
        m_Modifiers.append(m_pScreen->modifier(m));
    }
    ui_->m_pLabelKeyboardSummary->setText(KeyboardSettingsDialog::summary(m_Modifiers));

    ui_->m_pCheckBoxCornerTopLeft->setChecked(m_pScreen->switchCorner(Screen::SwitchCorner::TopLeft));
    ui_->m_pCheckBoxCornerTopRight->setChecked(m_pScreen->switchCorner(Screen::SwitchCorner::TopRight));
    ui_->m_pCheckBoxCornerBottomLeft->setChecked(m_pScreen->switchCorner(Screen::SwitchCorner::BottomLeft));
    ui_->m_pCheckBoxCornerBottomRight->setChecked(m_pScreen->switchCorner(Screen::SwitchCorner::BottomRight));
    ui_->m_pSpinBoxSwitchCornerSize->setValue(m_pScreen->switchCornerSize());

    ui_->m_pCheckBoxCapsLock->setChecked(m_pScreen->fix(Screen::Fix::CapsLock));
    ui_->m_pCheckBoxNumLock->setChecked(m_pScreen->fix(Screen::Fix::NumLock));
    ui_->m_pCheckBoxScrollLock->setChecked(m_pScreen->fix(Screen::Fix::ScrollLock));
    ui_->m_pCheckBoxXTest->setChecked(m_pScreen->fix(Screen::Fix::XTest));
    ui_->m_pCheckBoxPreserveFocus->setChecked(m_pScreen->fix(Screen::Fix::PreserveFocus));
    ui_->m_pCheckBoxReverseScroll->setChecked(m_pScreen->reverseScroll());

    // rarely needed; open it only when something in it is already in use.
    const bool advancedUsed = ui_->m_pListAliases->count() > 0 ||
        m_pScreen->fixes().contains(true);
    ui_->m_pWidgetAdvanced->setVisible(advancedUsed);
    ui_->m_pButtonAdvanced->setChecked(advancedUsed);
    connect(ui_->m_pButtonAdvanced, &QPushButton::toggled, this, [this](bool on) {
        ui_->m_pWidgetAdvanced->setVisible(on);
        adjustSize();
    });
}

void ScreenSettingsDialog::accept()
{
    if (ui_->m_pLineEditName->text().isEmpty())
    {
        QMessageBox::warning(
            this, tr("화면 이름 없음"),
            tr("화면 이름을 입력하거나 취소를 누르세요."));
        return;
    }

    bool validNames = isValidScreenName(ui_->m_pLineEditName->text());
    for (int i = 0; i < ui_->m_pListAliases->count(); i++) {
        validNames = validNames && isValidScreenName(ui_->m_pListAliases->item(i)->text());
    }
    if (!validNames) {
        QMessageBox::warning(this, tr("쓸 수 없는 이름"),
            tr("이름과 별칭에는 영문, 숫자, -, _, .만 쓸 수 있습니다. -로 시작하거나 끝날 수 없습니다."));
        return;
    }

    for (int i = 0; i < ui_->m_pListAliases->count(); i++)
    {
        if (ui_->m_pListAliases->item(i)->text() == ui_->m_pLineEditName->text())
        {
            QMessageBox::warning(
                this, tr("화면 이름과 별칭이 같음"),
                tr("화면 이름과 같은 별칭은 쓸 수 없습니다. "
                   "별칭을 지우거나 화면 이름을 바꾸세요."));
            return;
        }
    }

    m_pScreen->init();
    m_pScreen->setName(ui_->m_pLineEditName->text());

    for (int i = 0; i < ui_->m_pListAliases->count(); i++)
    {
        const QString alias(ui_->m_pListAliases->item(i)->text());
        m_pScreen->addAlias(alias);
    }

    for (int i = 0; i < m_Modifiers.size(); ++i) {
        m_pScreen->setModifier(static_cast<Screen::Modifier>(i), m_Modifiers[i]);
    }
    m_pScreen->keyMappings() = m_KeyMappings;

    m_pScreen->setSwitchCorner(Screen::SwitchCorner::TopLeft, ui_->m_pCheckBoxCornerTopLeft->isChecked());
    m_pScreen->setSwitchCorner(Screen::SwitchCorner::TopRight, ui_->m_pCheckBoxCornerTopRight->isChecked());
    m_pScreen->setSwitchCorner(Screen::SwitchCorner::BottomLeft, ui_->m_pCheckBoxCornerBottomLeft->isChecked());
    m_pScreen->setSwitchCorner(Screen::SwitchCorner::BottomRight, ui_->m_pCheckBoxCornerBottomRight->isChecked());
    m_pScreen->setSwitchCornerSize(ui_->m_pSpinBoxSwitchCornerSize->value());

    m_pScreen->setFix(Screen::Fix::CapsLock, ui_->m_pCheckBoxCapsLock->isChecked());
    m_pScreen->setFix(Screen::Fix::NumLock, ui_->m_pCheckBoxNumLock->isChecked());
    m_pScreen->setFix(Screen::Fix::ScrollLock, ui_->m_pCheckBoxScrollLock->isChecked());
    m_pScreen->setFix(Screen::Fix::XTest, ui_->m_pCheckBoxXTest->isChecked());
    m_pScreen->setFix(Screen::Fix::PreserveFocus, ui_->m_pCheckBoxPreserveFocus->isChecked());
    m_pScreen->setReverseScroll(ui_->m_pCheckBoxReverseScroll->isChecked());

    QDialog::accept();
}

void ScreenSettingsDialog::on_m_pButtonAddAlias_clicked()
{
    if (!ui_->m_pLineEditAlias->text().isEmpty() && ui_->m_pListAliases->findItems(ui_->m_pLineEditAlias->text(), Qt::MatchFixedString).isEmpty())
    {
        new QListWidgetItem(ui_->m_pLineEditAlias->text(), ui_->m_pListAliases);
        ui_->m_pLineEditAlias->clear();
    }
}

void ScreenSettingsDialog::on_m_pLineEditAlias_textChanged(const QString& text)
{
    ui_->m_pButtonAddAlias->setEnabled(!text.isEmpty());
}

void ScreenSettingsDialog::on_m_pButtonRemoveAlias_clicked()
{
    QList<QListWidgetItem*> items = ui_->m_pListAliases->selectedItems();

    for (int i = 0; i < items.count(); i++)
        delete items[i];
}

void ScreenSettingsDialog::on_m_pListAliases_itemSelectionChanged()
{
    ui_->m_pButtonRemoveAlias->setEnabled(!ui_->m_pListAliases->selectedItems().isEmpty());
}

void ScreenSettingsDialog::on_m_pButtonKeyboardSettings_clicked()
{
    KeyboardSettingsDialog dialog(this, m_Modifiers, m_KeyMappings);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    m_Modifiers = dialog.modifiers();
    m_KeyMappings = dialog.keyMappings();
    ui_->m_pLabelKeyboardSummary->setText(KeyboardSettingsDialog::summary(m_Modifiers));
}

ScreenSettingsDialog::~ScreenSettingsDialog() = default;
