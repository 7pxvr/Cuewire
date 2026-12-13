#if defined(SOUNDUX_UI_QT)
#include "soundpad_dialogs.hpp"
#include "dialogs.hpp"
#include "qt_window.hpp"
#include "ui_helpers.hpp"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <core/global/globals.hpp>
#include <helper/misc/misc.hpp>
#include <map>

namespace Soundux::Objects
{
    namespace
    {
        class KeycapDelegate : public QStyledItemDelegate
        {
          public:
            using QStyledItemDelegate::QStyledItemDelegate;

            void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
            {
                const QString text = index.data(Qt::DisplayRole).toString().trimmed();
                if (text.isEmpty() || text == QObject::tr("Not set"))
                {
                    QStyledItemDelegate::paint(painter, option, index);
                    return;
                }

                QStyleOptionViewItem opt(option);
                initStyleOption(&opt, index);
                opt.text.clear();
                if (const QWidget *w = opt.widget; w && w->style())
                {
                    w->style()->drawControl(QStyle::CE_ItemViewItem, &opt, painter, w);
                }

                const QStringList parts = text.split(QStringLiteral("+"), Qt::SkipEmptyParts);
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing, true);

                QFont capFont = opt.font;
                if (capFont.pointSize() > 9)
                {
                    capFont.setPointSize(capFont.pointSize() - 1);
                }
                capFont.setBold(true);
                painter->setFont(capFont);

                const QFontMetrics fm(capFont);
                const bool selected = (opt.state & QStyle::State_Selected);
                const QColor bgCol =
                    selected ? opt.palette.color(QPalette::Highlight).darker(125) : opt.palette.color(QPalette::Button);
                const QColor borderCol =
                    selected ? opt.palette.color(QPalette::HighlightedText) : opt.palette.color(QPalette::Mid);
                const QColor textCol =
                    selected ? opt.palette.color(QPalette::HighlightedText) : opt.palette.color(QPalette::ButtonText);
                const QColor plusCol =
                    selected ? opt.palette.color(QPalette::HighlightedText) : opt.palette.color(QPalette::PlaceholderText);

                int x = opt.rect.left() + 6;
                const int capH = std::min(opt.rect.height() - 6, fm.height() + 4);
                const int y = opt.rect.top() + (opt.rect.height() - capH) / 2;

                for (int i = 0; i < parts.size(); ++i)
                {
                    const QString cap = parts[i].trimmed();
                    if (cap.isEmpty())
                    {
                        continue;
                    }
                    if (i > 0)
                    {
                        const int plusW = fm.horizontalAdvance(QStringLiteral("+")) + 4;
                        painter->setPen(plusCol);
                        painter->drawText(QRect(x, y, plusW, capH), Qt::AlignCenter, QStringLiteral("+"));
                        x += plusW;
                    }
                    const int capW = std::max(22, fm.horizontalAdvance(cap) + 12);
                    const QRectF capRect(static_cast<qreal>(x) + 0.5, static_cast<qreal>(y) + 0.5,
                                         static_cast<qreal>(capW) - 1.0, static_cast<qreal>(capH) - 1.0);
                    painter->setPen(QPen(borderCol, 1.0));
                    painter->setBrush(bgCol);
                    painter->drawRoundedRect(capRect, 4.0, 4.0);
                    painter->setPen(textCol);
                    painter->drawText(capRect, Qt::AlignCenter, cap);
                    x += capW + 2;
                }

                painter->restore();
            }

            QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
            {
                QSize s = QStyledItemDelegate::sizeHint(option, index);
                const QString text = index.data(Qt::DisplayRole).toString().trimmed();
                if (!text.isEmpty() && text != QObject::tr("Not set"))
                {
                    const QStringList parts = text.split(QStringLiteral("+"), Qt::SkipEmptyParts);
                    int w = 12;
                    for (int i = 0; i < parts.size(); ++i)
                    {
                        if (i > 0)
                        {
                            w += option.fontMetrics.horizontalAdvance(QStringLiteral("+")) + 4;
                        }
                        w += std::max(22, option.fontMetrics.horizontalAdvance(parts[i].trimmed()) + 14) + 2;
                    }
                    s.setWidth(std::max(s.width(), w));
                }
                s.setHeight(std::max(s.height(), 28));
                return s;
            }
        };
    } // namespace

    // ======================== HotkeyOverviewDialog ========================

    HotkeyOverviewDialog::HotkeyOverviewDialog(QtWindow *ownerWindow, QWidget *parent)
        : QDialog(parent), owner(ownerWindow)
    {
        setWindowTitle(tr("Hotkey Overview"));
        setMinimumSize(640, 440);

        auto *layout = new QVBoxLayout(this);

        auto *topRow = new QHBoxLayout();
        filterEdit = new QLineEdit(this);
        filterEdit->setPlaceholderText(tr("Filter sounds or hotkeys..."));
        filterEdit->setClearButtonEnabled(true);
        conflictsOnlyCheck = new QCheckBox(tr("Conflicts only"), this);
        showUnboundCheck = new QCheckBox(tr("Show unbound"), this);
        topRow->addWidget(filterEdit, 1);
        topRow->addWidget(conflictsOnlyCheck);
        topRow->addWidget(showUnboundCheck);
        layout->addLayout(topRow);

        tree = new QTreeWidget(this);
        tree->setColumnCount(4);
        tree->setHeaderLabels({tr("Action / Sound"), tr("Tab"), tr("Hotkey"), tr("Status")});
        tree->setRootIsDecorated(false);
        tree->setAlternatingRowColors(true);
        tree->setUniformRowHeights(true);
        tree->setItemDelegateForColumn(2, new KeycapDelegate(tree));
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
        layout->addWidget(tree, 1);

        auto *btnRow = new QHBoxLayout();
        editBtn = new QPushButton(tr("Edit Hotkey..."), this);
        clearBtn = new QPushButton(tr("Clear Hotkey"), this);
        auto *closeBtn = new QPushButton(tr("Close"), this);
        btnRow->addWidget(editBtn);
        btnRow->addWidget(clearBtn);
        btnRow->addStretch(1);
        btnRow->addWidget(closeBtn);
        layout->addLayout(btnRow);

        connect(filterEdit, &QLineEdit::textChanged, this, &HotkeyOverviewDialog::rebuildList);
        connect(conflictsOnlyCheck, &QCheckBox::toggled, this, &HotkeyOverviewDialog::rebuildList);
        connect(showUnboundCheck, &QCheckBox::toggled, this, &HotkeyOverviewDialog::rebuildList);
        connect(editBtn, &QPushButton::clicked, this, &HotkeyOverviewDialog::editSelected);
        connect(clearBtn, &QPushButton::clicked, this, &HotkeyOverviewDialog::clearSelected);
        connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *, int) { editSelected(); });
        connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *, QTreeWidgetItem *) {
            updateActionButtons();
        });
        connect(closeBtn, &QPushButton::clicked, this, &QDialog::close);

        rebuildList();
    }

    void HotkeyOverviewDialog::updateActionButtons()
    {
        auto *cur = tree ? tree->currentItem() : nullptr;
        const bool isWaylandPtt =
            cur && cur->data(0, Qt::UserRole).toString() == QLatin1String("ptt") && Helpers::isWaylandSession();
        editBtn->setEnabled(cur != nullptr && !isWaylandPtt);
        clearBtn->setEnabled(cur != nullptr && (!isWaylandPtt || !Globals::gSettings.pushToTalkKeys.empty()));
    }

    void HotkeyOverviewDialog::refresh()
    {
        rebuildList();
    }

    void HotkeyOverviewDialog::rebuildList()
    {
        struct Entry
        {
            QString kind; // "stop", "random", "ptt", "sound"
            std::uint32_t soundId = 0;
            QString label;
            QString tabName;
            std::vector<int> keys;
            QString seq;
        };

        std::vector<Entry> entries;
        entries.push_back({QStringLiteral("stop"), 0, tr("Stop All Sounds"), tr("Global"),
                           Globals::gSettings.stopHotkey,
                           QString::fromStdString(Globals::gHotKeys.getKeySequence(Globals::gSettings.stopHotkey))});
        entries.push_back({QStringLiteral("random"), 0, tr("Play Random Sound"), tr("Global"),
                           Globals::gSettings.randomHotkey,
                           QString::fromStdString(Globals::gHotKeys.getKeySequence(Globals::gSettings.randomHotkey))});
        entries.push_back({QStringLiteral("ptt"), 0, tr("Push-to-Talk Keys"), tr("Global"),
                           Globals::gSettings.pushToTalkKeys,
                           QString::fromStdString(Globals::gHotKeys.getKeySequence(Globals::gSettings.pushToTalkKeys))});

        for (const auto &tab : Globals::gData.getTabs())
        {
            const QString tName = QString::fromStdString(tab.name);
            for (const auto &sound : tab.sounds)
            {
                const auto seq = QString::fromStdString(Globals::gHotKeys.getKeySequence(sound.hotkeys));
                entries.push_back({QStringLiteral("sound"), sound.id, QString::fromStdString(sound.name), tName,
                                   sound.hotkeys, seq});
            }
        }

        std::map<QString, int> seqCounts;
        for (const auto &e : entries)
        {
            if (e.kind == QLatin1String("ptt") && Helpers::isWaylandSession())
            {
                continue;
            }
            if (!e.seq.isEmpty())
            {
                seqCounts[e.seq]++;
            }
        }

        const QString filter = filterEdit->text().trimmed().toLower();
        const bool showUnbound = showUnboundCheck->isChecked();
        const bool conflictsOnly = conflictsOnlyCheck && conflictsOnlyCheck->isChecked();

        QString prevKind;
        std::uint32_t prevSoundId = 0;
        if (auto *cur = tree->currentItem())
        {
            prevKind = cur->data(0, Qt::UserRole).toString();
            prevSoundId = cur->data(0, Qt::UserRole + 1).toUInt();
        }

        tree->clear();
        QTreeWidgetItem *restoredItem = nullptr;
        for (const auto &e : entries)
        {
            const bool isWaylandPtt = (e.kind == QLatin1String("ptt") && Helpers::isWaylandSession());
            const bool hasConflict = !isWaylandPtt && !e.seq.isEmpty() && seqCounts[e.seq] > 1;

            if (conflictsOnly && !hasConflict)
            {
                continue;
            }
            if (!conflictsOnly && e.kind == QLatin1String("sound") && e.keys.empty() && !showUnbound)
            {
                continue;
            }
            if (!filter.isEmpty() && !e.label.toLower().contains(filter) && !e.tabName.toLower().contains(filter) &&
                !e.seq.toLower().contains(filter))
            {
                continue;
            }

            auto *item = new QTreeWidgetItem(tree);
            item->setSizeHint(0, QSize(0, 28));
            item->setText(0, e.label);
            item->setText(1, e.tabName);
            item->setText(2, e.seq.isEmpty() ? tr("Not set") : e.seq);

            if (isWaylandPtt)
            {
                item->setText(3, tr("Unavailable on Wayland"));
                item->setForeground(3, palette().brush(QPalette::Disabled, QPalette::Text));
                const QString note = tr("Push-to-Talk key simulation is not supported on Wayland.");
                item->setToolTip(0, note);
                item->setToolTip(3, note);
            }
            else
            {
                item->setText(3, hasConflict ? tr("Conflict") : (e.seq.isEmpty() ? QString() : tr("OK")));
                if (hasConflict)
                {
                    item->setForeground(3, QBrush(QColor(217, 83, 79)));
                }
            }
            item->setData(0, Qt::UserRole, e.kind);
            item->setData(0, Qt::UserRole + 1, static_cast<unsigned int>(e.soundId));
            if (!prevKind.isEmpty() && e.kind == prevKind && e.soundId == prevSoundId)
            {
                restoredItem = item;
            }
        }

        if (restoredItem)
        {
            tree->setCurrentItem(restoredItem);
        }
        updateActionButtons();
    }

    void HotkeyOverviewDialog::editSelected()
    {
        auto *item = tree->currentItem();
        if (!item || !owner)
        {
            return;
        }
        const auto kind = item->data(0, Qt::UserRole).toString();
        const auto soundId = item->data(0, Qt::UserRole + 1).toUInt();
        if (kind == QLatin1String("ptt") && Helpers::isWaylandSession())
        {
            return;
        }

        std::vector<int> current;
        if (kind == QLatin1String("stop"))
        {
            current = Globals::gSettings.stopHotkey;
        }
        else if (kind == QLatin1String("random"))
        {
            current = Globals::gSettings.randomHotkey;
        }
        else if (kind == QLatin1String("ptt"))
        {
            current = Globals::gSettings.pushToTalkKeys;
        }
        else if (auto sound = Globals::gData.getSound(soundId))
        {
            current = sound->get().hotkeys;
        }

        const std::optional<std::uint32_t> targetSoundId =
            (kind == QLatin1String("sound")) ? std::optional<std::uint32_t>(soundId) : std::nullopt;
        if (auto keys = owner->promptHotkey(item->text(0), current, this, targetSoundId))
        {
            if (kind == QLatin1String("sound"))
            {
                owner->setSoundHotkey(soundId, *keys);
                owner->rebuildSoundsFromExternal();
            }
            else
            {
                auto next = Globals::gSettings;
                if (kind == QLatin1String("stop"))
                {
                    next.stopHotkey = *keys;
                }
                else if (kind == QLatin1String("random"))
                {
                    next.randomHotkey = *keys;
                }
                else if (kind == QLatin1String("ptt"))
                {
                    next.pushToTalkKeys = *keys;
                }
                owner->applySettingsFromUi(next);
            }
            rebuildList();
        }
    }

    void HotkeyOverviewDialog::clearSelected()
    {
        auto *item = tree->currentItem();
        if (!item || !owner)
        {
            return;
        }
        const auto kind = item->data(0, Qt::UserRole).toString();
        const auto soundId = item->data(0, Qt::UserRole + 1).toUInt();

        if (kind == QLatin1String("sound"))
        {
            owner->setSoundHotkey(soundId, {});
            owner->rebuildSoundsFromExternal();
        }
        else
        {
            auto next = Globals::gSettings;
            if (kind == QLatin1String("stop"))
            {
                next.stopHotkey.clear();
            }
            else if (kind == QLatin1String("random"))
            {
                next.randomHotkey.clear();
            }
            else if (kind == QLatin1String("ptt"))
            {
                next.pushToTalkKeys.clear();
            }
            owner->applySettingsFromUi(next);
        }
        rebuildList();
    }

} // namespace Soundux::Objects
#endif
