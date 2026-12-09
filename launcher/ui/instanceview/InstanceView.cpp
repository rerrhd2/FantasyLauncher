// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "InstanceView.h"

#include <QAccessible>
#include <QApplication>
#include <QCache>
#include <QDrag>
#include <QFont>
#include <QListView>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPersistentModelIndex>
#include <QScrollBar>
#include <QtMath>

#include "VisualGroup.h"
#include "ui/themes/CatPainter.h"
#include "ui/themes/ThemeManager.h"

#include <Application.h>
#include <InstanceList.h>

namespace {
// A child overlay, rather than the style's QRubberBand: some styles only paint a mask/outline.
class InstanceSelectionRubberBand final : public QWidget {
   public:
    explicit InstanceSelectionRubberBand(QWidget* parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("instanceSelectionRubberBand"));
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        hide();
    }

   protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setPen(QPen(QColor(164, 112, 255, 230), 1));
        painter.setBrush(QColor(139, 92, 246, 48));
        painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    }
};
}  // namespace

InstanceView::InstanceView(QWidget* parent) : QAbstractItemView(parent)
{
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setAcceptDrops(true);
    setAutoScroll(true);
    setPaintCat(APPLICATION->settings()->get("TheCat").toBool());
    m_selectionRubberBand = new InstanceSelectionRubberBand(viewport());
    m_selectionScrollTimer.setInterval(30);
    connect(&m_selectionScrollTimer, &QTimer::timeout, this, &InstanceView::autoScrollSelection);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, viewport(), QOverload<>::of(&QWidget::update));
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, viewport(), QOverload<>::of(&QWidget::update));
}

InstanceView::~InstanceView()
{
    m_selectionScrollTimer.stop();
    qDeleteAll(m_groups);
    m_groups.clear();
    if (m_cat) {
        m_cat->deleteLater();
    }
}

void InstanceView::setModel(QAbstractItemModel* model)
{
    if (model == this->model()) {
        return;
    }
    resetMouseInteraction();
    m_selectionAnchor = QModelIndex();
    for (const auto& connection : m_modelConnections) {
        disconnect(connection);
    }
    m_modelConnections.clear();
    m_geometryCache.clear();
    qDeleteAll(m_groups);
    m_groups.clear();
    QAbstractItemView::setModel(model);
    if (model) {
        m_modelConnections = {
            connect(model, &QAbstractItemModel::modelReset, this, &InstanceView::modelReset),
            connect(model, &QAbstractItemModel::rowsRemoved, this, &InstanceView::rowsRemoved),
            connect(model, &QAbstractItemModel::modelAboutToBeReset, this, &InstanceView::resetMouseInteraction),
            connect(model, &QAbstractItemModel::layoutAboutToBeChanged, this, &InstanceView::resetMouseInteraction),
            connect(model, &QAbstractItemModel::rowsAboutToBeInserted, this, &InstanceView::resetMouseInteraction),
            connect(model, &QAbstractItemModel::rowsAboutToBeMoved, this, &InstanceView::resetMouseInteraction),
            connect(model, &QObject::destroyed, this, &InstanceView::resetMouseInteraction),
        };
    }
    scheduleDelayedItemsLayout();
}

void InstanceView::dataChanged([[maybe_unused]] const QModelIndex& topLeft,
                               [[maybe_unused]] const QModelIndex& bottomRight,
                               [[maybe_unused]] const QList<int>& roles)
{
    scheduleDelayedItemsLayout();
}
void InstanceView::rowsInserted([[maybe_unused]] const QModelIndex& parent, [[maybe_unused]] int start, [[maybe_unused]] int end)
{
    scheduleDelayedItemsLayout();
}

void InstanceView::rowsAboutToBeRemoved([[maybe_unused]] const QModelIndex& parent, [[maybe_unused]] int start, [[maybe_unused]] int end)
{
    resetMouseInteraction();
    scheduleDelayedItemsLayout();
}

void InstanceView::modelReset()
{
    resetMouseInteraction();
    m_selectionAnchor = QModelIndex();
    scheduleDelayedItemsLayout();
}

void InstanceView::rowsRemoved()
{
    scheduleDelayedItemsLayout();
}

void InstanceView::currentChanged(const QModelIndex& current, const QModelIndex& previous)
{
    QAbstractItemView::currentChanged(current, previous);
    // TODO: for accessibility support, implement+register a factory, steal QAccessibleTable from Qt and return an instance of it for
    // InstanceView.
#ifndef QT_NO_ACCESSIBILITY
    if (QAccessible::isActive() && current.isValid()) {
        QAccessibleEvent event(this, QAccessible::Focus);
        event.setChild(current.row());
        QAccessible::updateAccessibility(&event);
    }
#endif /* !QT_NO_ACCESSIBILITY */
}

class LocaleString : public QString {
   public:
    LocaleString(const char* s) : QString(s) {}
    LocaleString(const QString& s) : QString(s) {}
};

inline bool operator<(const LocaleString& lhs, const LocaleString& rhs)
{
    return (QString::localeAwareCompare(lhs, rhs) < 0);
}

void InstanceView::updateScrollbar()
{
    int previousScroll = verticalScrollBar()->value();
    if (m_groups.isEmpty()) {
        verticalScrollBar()->setRange(0, 0);
    } else {
        int totalHeight = 0;
        // top margin
        totalHeight += m_categoryMargin;
        int itemScroll = 0;
        for (auto category : m_groups) {
            category->m_verticalPosition = totalHeight;
            totalHeight += category->totalHeight() + m_categoryMargin;
            if (!itemScroll && category->totalHeight() != 0) {
                itemScroll = category->contentHeight() / category->numRows();
            }
        }
        // do not divide by zero
        if (itemScroll == 0)
            itemScroll = 64;

        totalHeight += m_bottomMargin;
        verticalScrollBar()->setSingleStep(itemScroll);
        const int rowsPerPage = qMax(viewport()->height() / itemScroll, 1);
        verticalScrollBar()->setPageStep(rowsPerPage * itemScroll);

        verticalScrollBar()->setRange(0, qMax(0, totalHeight - viewport()->height()));
    }

    verticalScrollBar()->setValue(qMin(previousScroll, verticalScrollBar()->maximum()));
}

void InstanceView::updateGeometries()
{
    m_geometryCache.clear();
    m_currentItemsPerRow = calculateItemsPerRow();

    QMap<LocaleString, VisualGroup*> cats;

    for (int i = 0; model() && i < model()->rowCount(); ++i) {
        const QString groupName = model()->index(i, 0).data(InstanceViewRoles::GroupRole).toString();
        if (!cats.contains(groupName)) {
            VisualGroup* old = this->category(groupName);
            if (old) {
                auto cat = new VisualGroup(old);
                cats.insert(groupName, cat);
                cat->update();
            } else {
                auto cat = new VisualGroup(groupName, this);
                if (m_fVisibility) {
                    cat->collapsed = m_fVisibility(groupName);
                }
                cats.insert(groupName, cat);
                cat->update();
            }
        }
    }

    qDeleteAll(m_groups);
    m_groups = cats.values();
    updateScrollbar();
    if (state() == DragSelectingState) {
        updateDragSelection(m_selectionPosition);
    }
    viewport()->update();
}

bool InstanceView::isIndexHidden(const QModelIndex& index) const
{
    VisualGroup* cat = category(index);
    if (cat) {
        return cat->collapsed;
    } else {
        return false;
    }
}

VisualGroup* InstanceView::category(const QModelIndex& index) const
{
    return category(index.data(InstanceViewRoles::GroupRole).toString());
}

VisualGroup* InstanceView::category(const QString& cat) const
{
    for (auto group : m_groups) {
        if (group->text == cat) {
            return group;
        }
    }
    return nullptr;
}

VisualGroup* InstanceView::categoryAt(const QPoint& pos, VisualGroup::HitResults& result) const
{
    for (auto group : m_groups) {
        result = group->hitScan(pos);
        if (result != VisualGroup::NoHit) {
            return group;
        }
    }
    result = VisualGroup::NoHit;
    return nullptr;
}

QString InstanceView::groupNameAt(const QPoint& point)
{
    executeDelayedItemsLayout();

    VisualGroup::HitResults hitResult;
    auto group = categoryAt(point + offset(), hitResult);
    if (group && (hitResult & (VisualGroup::HeaderHit | VisualGroup::BodyHit))) {
        return group->text;
    }
    return QString();
}

int InstanceView::calculateItemsPerRow() const
{
    return qMax(1, qFloor((qreal)(contentWidth()) / (qreal)(itemWidth() + m_spacing)));
}

int InstanceView::contentWidth() const
{
    return viewport()->width() - m_leftMargin - m_rightMargin;
}

int InstanceView::itemWidth() const
{
    return m_itemWidth;
}

bool InstanceView::event(QEvent* event)
{
    switch (event->type()) {
        case QEvent::FocusOut:
        case QEvent::WindowDeactivate:
        case QEvent::Hide:
        case QEvent::UngrabMouse:
            resetMouseInteraction();
            break;
        case QEvent::EnabledChange:
            if (!isEnabled()) {
                resetMouseInteraction();
            }
            break;
        default:
            break;
    }
    return QAbstractItemView::event(event);
}

bool InstanceView::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::Hide) {
        resetMouseInteraction();
    }
    return QAbstractItemView::viewportEvent(event);
}

void InstanceView::resetMouseInteraction()
{
    m_selectionScrollTimer.stop();
    stopAutoScroll();
    if (m_selectionRubberBand) {
        m_selectionRubberBand->hide();
    }
    m_leftButtonPressed = false;
    m_pressedIndex = QModelIndex();
    m_pressedAlreadySelected = false;
    m_pressedGroup.clear();
    m_selectionBeforePress.clear();
    m_selectionOnRelease = QItemSelectionModel::NoUpdate;
    if (state() == DragSelectingState || state() == DraggingState || state() == ExpandingState || state() == CollapsingState) {
        setState(NoState);
    }
}

void InstanceView::setMouseCurrentIndex(const QModelIndex& index)
{
    if (!model() || !selectionModel() || !index.isValid() || index.model() != model()) {
        return;
    }
    if (index != currentIndex()) {
        m_currentCursorColumn = -1;
    }
    // Keep the item stationary under the mouse. Keyboard navigation still uses scrollTo().
    const bool autoScroll = hasAutoScroll();
    setAutoScroll(false);
    selectionModel()->setCurrentIndex(index, QItemSelectionModel::NoUpdate);
    setAutoScroll(autoScroll);
}

void InstanceView::mousePressEvent(QMouseEvent* event)
{
    resetMouseInteraction();
    executeDelayedItemsLayout();
    if (!model() || !selectionModel() || (event->button() != Qt::LeftButton && event->button() != Qt::RightButton)) {
        event->ignore();
        return;
    }

    const QPoint visualPos = event->pos();
    const QPoint geometryPos = visualPos + offset();
    const QPersistentModelIndex index = indexAt(visualPos);
    const bool control = event->modifiers() & Qt::ControlModifier;
    const bool shift = event->modifiers() & Qt::ShiftModifier;
    const bool multiple = selectionMode() != SingleSelection && selectionMode() != NoSelection;

    m_pressedIndex = index;
    m_pressedAlreadySelected = selectionModel()->isSelected(index);
    m_pressedPosition = geometryPos;
    m_selectionPosition = visualPos;
    m_leftButtonPressed = event->button() == Qt::LeftButton;
    m_selectionBeforePress = selectionModel()->selection();
    m_dragSelectionCommand = multiple && control                 ? QItemSelectionModel::Toggle
                             : multiple && shift                 ? QItemSelectionModel::Select
                             : selectionMode() == MultiSelection ? QItemSelectionModel::Toggle
                                                                 : QItemSelectionModel::ClearAndSelect;

    if (m_leftButtonPressed) {
        VisualGroup::HitResults hitResult;
        auto* group = categoryAt(geometryPos, hitResult);
        if (group && (hitResult & VisualGroup::CheckboxHit)) {
            // Store a name, not a VisualGroup pointer: a delayed layout may rebuild the groups before release.
            m_pressedGroup = group->text;
            setState(group->collapsed ? ExpandingState : CollapsingState);
            event->accept();
            return;
        }
    }

    if (index.isValid() && (index.flags() & Qt::ItemIsEnabled)) {
        if (!m_selectionAnchor.isValid()) {
            m_selectionAnchor = currentIndex().isValid() ? currentIndex() : QModelIndex(index);
        }
        setMouseCurrentIndex(index);
        // currentChanged/selectionChanged handlers are allowed to replace or reset the model.
        if (!index.isValid() || index.model() != model() || m_pressedIndex != index || !selectionModel()) {
            return;
        }
        if (selectionMode() != NoSelection && (index.flags() & Qt::ItemIsSelectable)) {
            if (event->button() == Qt::RightButton) {
                // A context menu on an existing selection must not collapse it.
                if (!m_pressedAlreadySelected) {
                    selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
                }
            } else if (multiple && shift) {
                selectionModel()->select(selectionBetween(m_selectionAnchor, index),
                                         control ? QItemSelectionModel::Select : QItemSelectionModel::ClearAndSelect);
            } else if (multiple && (control || selectionMode() == MultiSelection)) {
                if (m_pressedAlreadySelected) {
                    m_selectionOnRelease = QItemSelectionModel::Toggle;
                } else {
                    selectionModel()->select(index, QItemSelectionModel::Select);
                }
            } else if (m_pressedAlreadySelected && multiple) {
                // Defer collapsing a multiple selection until release so it can still be dragged.
                m_selectionOnRelease = QItemSelectionModel::ClearAndSelect;
            } else {
                selectionModel()->select(index, QItemSelectionModel::ClearAndSelect);
            }
        }
        if (!index.isValid() || index.model() != model() || m_pressedIndex != index) {
            return;
        }
        if (m_leftButtonPressed && !shift) {
            m_selectionAnchor = index;
        }
        emit pressed(index);
    } else if (m_leftButtonPressed && selectionMode() != NoSelection && !control && !shift && selectionMode() != MultiSelection) {
        selectionModel()->clearSelection();
    }
    event->accept();
}

void InstanceView::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_leftButtonPressed) {
        return;
    }
    if (!(event->buttons() & Qt::LeftButton) || !model() || !selectionModel()) {
        resetMouseInteraction();
        return;
    }
    executeDelayedItemsLayout();
    if (!m_leftButtonPressed || state() == ExpandingState || state() == CollapsingState || state() == DraggingState) {
        return;
    }
    if (state() != DragSelectingState &&
        (m_pressedPosition - offset() - event->pos()).manhattanLength() < QApplication::startDragDistance()) {
        return;
    }

    if (m_pressedIndex.isValid() && state() != DragSelectingState) {
        // InstanceList deliberately doesn't set ItemIsDragEnabled; retain its existing custom drag path.
        if (selectionModel()->isSelected(m_pressedIndex) && (m_pressedIndex.flags() & Qt::ItemIsEnabled)) {
            setState(DraggingState);
            m_leftButtonPressed = false;  // A drag's release must never click/activate an instance.
            m_selectionOnRelease = QItemSelectionModel::NoUpdate;
            startDrag(model()->supportedDragActions());
        }
        resetMouseInteraction();
        return;
    }

    if (selectionMode() != NoSelection) {
        setState(DragSelectingState);
        updateDragSelection(event->pos());
    }
    event->accept();
}

void InstanceView::updateDragSelection(const QPoint& position)
{
    if (!m_leftButtonPressed || state() != DragSelectingState || !model() || !selectionModel()) {
        return;
    }
    m_selectionPosition = position;
    const bool multiple = selectionMode() != SingleSelection && selectionMode() != NoSelection;
    const QRect rect = multiple ? QRect(m_pressedPosition - offset(), position).normalized() : QRect(position, position);
    if (multiple) {
        m_selectionRubberBand->setGeometry(rect);
        m_selectionRubberBand->raise();
        m_selectionRubberBand->show();
    } else {
        m_selectionRubberBand->hide();
    }

    // Recompute against the original selection, not the last mouse move. Ctrl must toggle each item only once,
    // and shrinking/reversing the rectangle must restore items that have left it.
    QItemSelection selection = selectionInRect(rect);
    if (multiple && !(m_dragSelectionCommand & QItemSelectionModel::Clear)) {
        QItemSelection combined = m_selectionBeforePress;
        combined.merge(selection, m_dragSelectionCommand);
        selection = combined;
    }
    selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    if (!m_leftButtonPressed || state() != DragSelectingState || !model() || !selectionModel()) {
        return;
    }

    QModelIndex current = indexAt(position);
    if (!current.isValid() || !selectionModel()->isSelected(current)) {
        // Keep real Prism actions pointed at a selected item, including when the cursor is over a gap.
        const auto selected = selectionModel()->selectedIndexes();
        current = selected.isEmpty() ? QModelIndex() : selected.last();
    }
    if (current.isValid() && (current.flags() & Qt::ItemIsEnabled)) {
        setMouseCurrentIndex(current);
    } else if (selectionModel()->selectedIndexes().isEmpty()) {
        selectionModel()->clearCurrentIndex();
    }
    if (!m_leftButtonPressed || state() != DragSelectingState) {
        return;
    }

    const QRect bounds = viewport()->rect();
    const int margin = autoScrollMargin();
    if (hasAutoScroll() && (position.x() < margin || position.x() > bounds.right() - margin || position.y() < margin ||
                            position.y() > bounds.bottom() - margin)) {
        if (!m_selectionScrollTimer.isActive()) {
            m_selectionScrollTimer.start();
        }
    } else {
        m_selectionScrollTimer.stop();
    }
}

void InstanceView::autoScrollSelection()
{
    if (!m_leftButtonPressed || state() != DragSelectingState || !hasAutoScroll() || !model() || !selectionModel()) {
        m_selectionScrollTimer.stop();
        return;
    }
    const auto scroll = [](QScrollBar* bar, int position, int extent, int margin) {
        int delta = 0;
        if (position < margin) {
            delta = -qMin(bar->singleStep(), margin - position);
        } else if (position > extent - margin) {
            delta = qMin(bar->singleStep(), position - extent + margin);
        }
        bar->setValue(bar->value() + delta);
    };
    scroll(horizontalScrollBar(), m_selectionPosition.x(), viewport()->width(), autoScrollMargin());
    scroll(verticalScrollBar(), m_selectionPosition.y(), viewport()->height(), autoScrollMargin());
}

void InstanceView::mouseReleaseEvent(QMouseEvent* event)
{
    executeDelayedItemsLayout();
    if (event->button() != Qt::LeftButton || !m_leftButtonPressed || !model() || !selectionModel()) {
        resetMouseInteraction();
        return;
    }

    if (state() == ExpandingState || state() == CollapsingState) {
        VisualGroup::HitResults hitResult;
        auto* group = categoryAt(event->pos() + offset(), hitResult);
        const bool collapsed = state() == CollapsingState;
        const bool toggle = group && group->text == m_pressedGroup && (hitResult & VisualGroup::CheckboxHit);
        const QString groupName = m_pressedGroup;
        resetMouseInteraction();
        if (toggle) {
            group->collapsed = collapsed;
            emit groupStateChanged(groupName, collapsed);
            updateGeometries();
        }
        event->accept();
        return;
    }

    const bool dragSelecting = state() == DragSelectingState;
    if (dragSelecting) {
        updateDragSelection(event->pos());
    }
    const QPersistentModelIndex index = indexAt(event->pos());
    const bool click =
        !dragSelecting && m_leftButtonPressed && index.isValid() && index == m_pressedIndex && (index.flags() & Qt::ItemIsEnabled);
    const bool alreadySelected = m_pressedAlreadySelected;
    const auto selectionOnRelease = m_selectionOnRelease;
    resetMouseInteraction();
    event->accept();
    if (!click) {
        return;
    }
    if (selectionOnRelease != QItemSelectionModel::NoUpdate) {
        selectionModel()->select(index, selectionOnRelease);
    }
    if (!index.isValid() || index.model() != model()) {
        return;
    }
    m_lastClickedIndex = index;
    emit clicked(index);
    // Signal handlers may change the model, including from a real Prism action.
    if (!index.isValid() || index.model() != model() || !(index.flags() & Qt::ItemIsEnabled)) {
        return;
    }
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    if (alreadySelected) {
        option.state |= QStyle::State_Selected;
    }
    if (style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, &option, this)) {
        emit activated(index);
    }
}

void InstanceView::mouseDoubleClickEvent(QMouseEvent* event)
{
    executeDelayedItemsLayout();
    if (event->button() != Qt::LeftButton || !model() || !selectionModel()) {
        return;
    }
    const QPersistentModelIndex index = indexAt(event->pos());
    if (!index.isValid() || !(index.flags() & Qt::ItemIsEnabled) || m_lastClickedIndex != index) {
        mousePressEvent(event);
        return;
    }
    resetMouseInteraction();
    emit doubleClicked(index);
    if (!index.isValid() || index.model() != model() || !(index.flags() & Qt::ItemIsEnabled)) {
        return;
    }
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    if (!style()->styleHint(QStyle::SH_ItemView_ActivateItemOnSingleClick, &option, this)) {
        emit activated(index);
    }
}

void InstanceView::setPaintCat(bool visible)
{
    if (m_cat) {
        disconnect(m_cat, &CatPainter::updateFrame, this, nullptr);
        delete m_cat;
        m_cat = nullptr;
    }
    if (visible) {
        m_cat = new CatPainter(APPLICATION->themeManager()->getCatPack(), this);
        connect(m_cat, &CatPainter::updateFrame, this, [this] { viewport()->update(); });
    }
}

void InstanceView::paintEvent([[maybe_unused]] QPaintEvent* event)
{
    executeDelayedItemsLayout();
    if (!model() || !selectionModel()) {
        return;
    }

    QPainter painter(this->viewport());

    if (m_cat) {
        m_cat->paint(&painter, this->viewport()->rect());
    }

    QStyleOptionViewItem option;
    initViewItemOption(&option);
    option.widget = this;

    if (model()->rowCount() == 0) {
        painter.save();
        QString emptyString = tr("Welcome!") + "\n" + tr("Click \"Add Instance\" to get started.");

        // calculate the rect for the overlay
        painter.setRenderHint(QPainter::Antialiasing, true);
        QFont font("sans", 20);
        font.setBold(true);

        QRect bounds = viewport()->geometry();
        bounds.moveTop(0);
        auto innerBounds = bounds;
        innerBounds.adjust(10, 10, -10, -10);

        QColor background = QApplication::palette().color(QPalette::WindowText);
        QColor foreground = QApplication::palette().color(QPalette::Base);
        foreground.setAlpha(190);
        painter.setFont(font);
        auto fontMetrics = painter.fontMetrics();
        auto textRect = fontMetrics.boundingRect(innerBounds, Qt::AlignHCenter | Qt::TextWordWrap, emptyString);
        textRect.moveCenter(bounds.center());

        auto wrapRect = textRect;
        wrapRect.adjust(-10, -10, 10, 10);

        // check if we are allowed to draw in our area
        if (!event->rect().intersects(wrapRect)) {
            return;
        }

        painter.setBrush(QBrush(background));
        painter.setPen(foreground);
        painter.drawRoundedRect(wrapRect, 5.0, 5.0);

        painter.setPen(foreground);
        painter.setFont(font);
        painter.drawText(textRect, Qt::AlignHCenter | Qt::TextWordWrap, emptyString);

        painter.restore();
        return;
    }

    int wpWidth = viewport()->width();
    option.rect.setWidth(wpWidth);
    for (auto* category : m_groups) {
        int y = category->verticalPosition();
        y -= verticalOffset();
        QRect backup = option.rect;
        int height = category->totalHeight();
        option.rect.setTop(y);
        option.rect.setHeight(height);
        option.rect.setLeft(m_leftMargin);
        option.rect.setRight(wpWidth - m_rightMargin);
        category->drawHeader(&painter, option);
        option.rect = backup;
    }

    for (int i = 0; i < model()->rowCount(); ++i) {
        const QModelIndex index = model()->index(i, 0);
        if (isIndexHidden(index)) {
            continue;
        }
        Qt::ItemFlags flags = index.flags();
        option.rect = visualRect(index);
        option.features |= QStyleOptionViewItem::WrapText;
        if (flags & Qt::ItemIsSelectable && selectionModel()->isSelected(index)) {
            option.state |= selectionModel()->isSelected(index) ? QStyle::State_Selected : QStyle::State_None;
        } else {
            option.state &= ~QStyle::State_Selected;
        }
        option.state |= (index == currentIndex()) ? QStyle::State_HasFocus : QStyle::State_None;
        if (!(flags & Qt::ItemIsEnabled)) {
            option.state &= ~QStyle::State_Enabled;
        }
        itemDelegate()->paint(&painter, option, index);
    }

    /*
     * Drop indicators for manual reordering...
     */
#if 0
    if (!m_lastDragPosition.isNull())
    {
        std::pair<VisualGroup *, VisualGroup::HitResults> pair = rowDropPos(m_lastDragPosition);
        VisualGroup *category = pair.first;
        VisualGroup::HitResults row = pair.second;
        if (category)
        {
            int internalRow = row - category->firstItemIndex;
            QLine line;
            if (internalRow >= category->numItems())
            {
                QRect toTheRightOfRect = visualRect(category->lastItem());
                line = QLine(toTheRightOfRect.topRight(), toTheRightOfRect.bottomRight());
            }
            else
            {
                QRect toTheLeftOfRect = visualRect(model()->index(row, 0));
                line = QLine(toTheLeftOfRect.topLeft(), toTheLeftOfRect.bottomLeft());
            }
            painter.save();
            painter.setPen(QPen(Qt::black, 3));
            painter.drawLine(line);
            painter.restore();
        }
    }
#endif
}

void InstanceView::resizeEvent([[maybe_unused]] QResizeEvent* event)
{
    int newItemsPerRow = calculateItemsPerRow();
    if (newItemsPerRow != m_currentItemsPerRow) {
        m_currentCursorColumn = -1;
        m_currentItemsPerRow = newItemsPerRow;
        updateGeometries();
    } else {
        updateScrollbar();
    }
}

void InstanceView::dragEnterEvent(QDragEnterEvent* event)
{
    executeDelayedItemsLayout();

    if (!isDragEventAccepted(event)) {
        return;
    }
    m_lastDragPosition = event->position().toPoint() + offset();
    viewport()->update();
    event->accept();
}

void InstanceView::dragMoveEvent(QDragMoveEvent* event)
{
    executeDelayedItemsLayout();

    if (!isDragEventAccepted(event)) {
        return;
    }
    m_lastDragPosition = event->position().toPoint() + offset();
    viewport()->update();
    event->accept();
}

void InstanceView::dragLeaveEvent([[maybe_unused]] QDragLeaveEvent* event)
{
    executeDelayedItemsLayout();

    m_lastDragPosition = QPoint();
    viewport()->update();
}

void InstanceView::dropEvent(QDropEvent* event)
{
    executeDelayedItemsLayout();

    m_lastDragPosition = QPoint();

    resetMouseInteraction();

    auto mimedata = event->mimeData();
    if (!mimedata) {
        return;
    }

    if (event->source() == this) {
        if (model() && (event->possibleActions() & Qt::MoveAction)) {
            std::pair<VisualGroup*, VisualGroup::HitResults> dropPos = rowDropPos(event->position().toPoint());
            const VisualGroup* group = dropPos.first;
            auto hitResult = dropPos.second;

            if (!group || hitResult == VisualGroup::HitResult::NoHit) {
                viewport()->update();
                return;
            }
            auto instanceId = QString::fromUtf8(mimedata->data("application/x-instanceid"));
            auto instanceList = APPLICATION->instances();
            instanceList->setInstanceGroup(instanceId, group->text);
            event->setDropAction(Qt::MoveAction);
            event->accept();

            updateGeometries();
            viewport()->update();
        }
        return;
    }

    // files dropped from outside?
    if (mimedata->hasUrls()) {
        auto urls = mimedata->urls();
        event->accept();
        emit droppedURLs(urls);
    }
}

void InstanceView::startDrag(Qt::DropActions supportedActions)
{
    executeDelayedItemsLayout();
    if (!model() || !selectionModel() || supportedActions == Qt::IgnoreAction) {
        return;
    }

    QModelIndexList indexes = selectionModel()->selectedIndexes();
    if (indexes.count() == 0)
        return;
    if (indexes.count() > 1 && m_pressedIndex.isValid()) {
        // InstanceList's drop protocol carries one instance id. Keep the established single-instance
        // group move working when ExtendedSelection has several items selected.
        indexes = { m_pressedIndex };
    }

    QMimeData* mimeData = model()->mimeData(indexes);
    if (!mimeData) {
        return;
    }
    QRect rect;
    QPixmap pixmap = renderToPixmap(indexes, &rect);
    QDrag* drag = new QDrag(this);
    drag->setPixmap(pixmap);
    drag->setMimeData(mimeData);
    drag->setHotSpot(m_pressedPosition - rect.topLeft());
    Qt::DropAction defaultDropAction = Qt::IgnoreAction;
    if (this->defaultDropAction() != Qt::IgnoreAction && (supportedActions & this->defaultDropAction())) {
        defaultDropAction = this->defaultDropAction();
    }
    /*auto action = */
    drag->exec(supportedActions, defaultDropAction);
}

QRect InstanceView::visualRect(const QModelIndex& index) const
{
    const_cast<InstanceView*>(this)->executeDelayedItemsLayout();

    return geometryRect(index).translated(-offset());
}

QRect InstanceView::geometryRect(const QModelIndex& index) const
{
    const_cast<InstanceView*>(this)->executeDelayedItemsLayout();

    if (!model() || !index.isValid() || index.model() != model() || isIndexHidden(index) || index.column() != 0) {
        return QRect();
    }

    int row = index.row();
    if (m_geometryCache.contains(row)) {
        return *m_geometryCache[row];
    }

    const VisualGroup* cat = category(index);
    if (!cat) {
        return QRect();
    }
    QPair<int, int> pos = cat->positionOf(index);
    int x = pos.first;
    // int y = pos.second;

    QStyleOptionViewItem option;
    initViewItemOption(&option);

    QRect out;
    out.setTop(cat->verticalPosition() + cat->headerHeight() + 5 + cat->rowTopOf(index));
    out.setLeft(m_spacing + x * (itemWidth() + m_spacing));
    out.setSize(itemDelegate()->sizeHint(option, index));
    m_geometryCache.insert(row, new QRect(out));
    return out;
}

QModelIndex InstanceView::indexAt(const QPoint& point) const
{
    const_cast<InstanceView*>(this)->executeDelayedItemsLayout();
    if (!model()) {
        return QModelIndex();
    }

    for (int i = 0; i < model()->rowCount(); ++i) {
        QModelIndex index = model()->index(i, 0);
        if (visualRect(index).contains(point)) {
            return index;
        }
    }
    return QModelIndex();
}

void InstanceView::setSelection(const QRect& rect, const QItemSelectionModel::SelectionFlags commands)
{
    executeDelayedItemsLayout();
    if (!model() || !selectionModel() || selectionMode() == NoSelection || commands == QItemSelectionModel::NoUpdate) {
        return;
    }
    // ClearAndSelect must be applied once to the whole set, including an empty rectangle selection.
    selectionModel()->select(selectionInRect(rect), commands);
}

QItemSelection InstanceView::selectionInRect(const QRect& rect) const
{
    const_cast<InstanceView*>(this)->executeDelayedItemsLayout();
    QItemSelection selection;
    if (!model()) {
        return selection;
    }
    const QRect contentRect = rect.normalized().translated(offset());
    for (int i = 0; i < model()->rowCount(); ++i) {
        const QModelIndex index = model()->index(i, 0);
        const auto flags = index.flags();
        if ((flags & Qt::ItemIsEnabled) && (flags & Qt::ItemIsSelectable) && geometryRect(index).intersects(contentRect)) {
            selection.select(index, index);
            if (selectionMode() == SingleSelection) {
                break;
            }
        }
    }
    return selection;
}

QItemSelection InstanceView::selectionBetween(const QModelIndex& first, const QModelIndex& last) const
{
    QItemSelection selection;
    if (!model() || !last.isValid() || last.model() != model()) {
        return selection;
    }
    QModelIndexList ordered;
    for (auto* group : m_groups) {
        if (!group->collapsed) {
            for (const auto& row : group->rows) {
                ordered.append(row.items);
            }
        }
    }
    const auto start = ordered.indexOf(first);
    const auto end = ordered.indexOf(last);
    if (start < 0 || end < 0) {
        selection.select(last, last);
        return selection;
    }
    // Groups may be sorted differently from model rows: Shift follows the visible order.
    for (auto i = qMin(start, end); i <= qMax(start, end); ++i) {
        const auto index = ordered.at(i);
        const auto flags = index.flags();
        if ((flags & Qt::ItemIsEnabled) && (flags & Qt::ItemIsSelectable)) {
            selection.select(index, index);
        }
    }
    return selection;
}

QPixmap InstanceView::renderToPixmap(const QModelIndexList& indices, QRect* r) const
{
    Q_ASSERT(r);
    auto paintPairs = draggablePaintPairs(indices, r);
    if (paintPairs.isEmpty()) {
        return QPixmap();
    }
    QPixmap pixmap(r->size());
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    option.state |= QStyle::State_Selected;
    for (int j = 0; j < paintPairs.count(); ++j) {
        option.rect = paintPairs.at(j).first.translated(-r->topLeft());
        const QModelIndex& current = paintPairs.at(j).second;
        itemDelegate()->paint(&painter, option, current);
    }
    return pixmap;
}

QList<std::pair<QRect, QModelIndex>> InstanceView::draggablePaintPairs(const QModelIndexList& indices, QRect* r) const
{
    Q_ASSERT(r);
    QRect& rect = *r;
    QList<std::pair<QRect, QModelIndex>> ret;
    for (int i = 0; i < indices.count(); ++i) {
        const QModelIndex& index = indices.at(i);
        const QRect current = geometryRect(index);
        ret += std::make_pair(current, index);
        rect |= current;
    }
    return ret;
}

bool InstanceView::isDragEventAccepted([[maybe_unused]] QDropEvent* event)
{
    return true;
}

std::pair<VisualGroup*, VisualGroup::HitResults> InstanceView::rowDropPos(const QPoint& pos)
{
    VisualGroup::HitResults hitResult;
    auto group = categoryAt(pos + offset(), hitResult);
    return std::make_pair(group, hitResult);
}

QPoint InstanceView::offset() const
{
    return QPoint(horizontalOffset(), verticalOffset());
}

QRegion InstanceView::visualRegionForSelection(const QItemSelection& selection) const
{
    QRegion region;
    if (!model()) {
        return region;
    }
    for (auto& range : selection) {
        if (!range.isValid() || range.model() != model()) {
            continue;
        }
        int start_row = range.top();
        int end_row = range.bottom();
        for (int row = start_row; row <= end_row; ++row) {
            int start_column = range.left();
            int end_column = range.right();
            for (int column = start_column; column <= end_column; ++column) {
                QModelIndex index = model()->index(row, column, rootIndex());
                region += visualRect(index);  // OK
            }
        }
    }
    return region;
}

QModelIndex InstanceView::moveCursor(QAbstractItemView::CursorAction cursorAction, Qt::KeyboardModifiers modifiers)
{
    auto current = currentIndex();
    if (!current.isValid()) {
        return current;
    }
    auto cat = category(current);
    int group_index = m_groups.indexOf(cat);
    if (group_index < 0)
        return current;

    QPair<int, int> pos = cat->positionOf(current);
    int column = pos.first;
    int row = pos.second;
    if (m_currentCursorColumn < 0) {
        m_currentCursorColumn = column;
    }
    // Handle different movement actions.
    switch (cursorAction) {
        case MoveUp: {
            if (row == 0) {
                int prevGroupIndex = group_index - 1;
                while (prevGroupIndex >= 0) {
                    auto prevGroup = m_groups[prevGroupIndex];
                    if (prevGroup->collapsed) {
                        prevGroupIndex--;
                        continue;
                    }
                    int newRow = prevGroup->numRows() - 1;
                    int newRowSize = prevGroup->rows[newRow].size();
                    int newColumn = m_currentCursorColumn;
                    if (m_currentCursorColumn >= newRowSize) {
                        newColumn = newRowSize - 1;
                    }
                    return prevGroup->rows[newRow][newColumn];
                }
            } else {
                int newRow = row - 1;
                int newRowSize = cat->rows[newRow].size();
                int newColumn = m_currentCursorColumn;
                if (m_currentCursorColumn >= newRowSize) {
                    newColumn = newRowSize - 1;
                }
                return cat->rows[newRow][newColumn];
            }
            return current;
        }
        case MoveDown: {
            if (row == cat->rows.size() - 1) {
                int nextGroupIndex = group_index + 1;
                while (nextGroupIndex < m_groups.size()) {
                    auto nextGroup = m_groups[nextGroupIndex];
                    if (nextGroup->collapsed) {
                        nextGroupIndex++;
                        continue;
                    }
                    int newRowSize = nextGroup->rows[0].size();
                    int newColumn = m_currentCursorColumn;
                    if (m_currentCursorColumn >= newRowSize) {
                        newColumn = newRowSize - 1;
                    }
                    return nextGroup->rows[0][newColumn];
                }
            } else {
                int newRow = row + 1;
                int newRowSize = cat->rows[newRow].size();
                int newColumn = m_currentCursorColumn;
                if (m_currentCursorColumn >= newRowSize) {
                    newColumn = newRowSize - 1;
                }
                return cat->rows[newRow][newColumn];
            }
            return current;
        }
        case MoveLeft: {
            if (column > 0) {
                m_currentCursorColumn = column - 1;
                return cat->rows[row][column - 1];
            } else if (row > 0) {
                row -= 1;
                int newRowSize = cat->rows[row].size();
                m_currentCursorColumn = newRowSize - 1;
                return cat->rows[row][m_currentCursorColumn];
            } else {
                int prevGroupIndex = group_index - 1;
                while (prevGroupIndex >= 0) {
                    auto prevGroup = m_groups[prevGroupIndex];
                    if (prevGroup->collapsed) {
                        prevGroupIndex--;
                        continue;
                    }
                    int lastRow = prevGroup->numRows() - 1;
                    int lastCol = prevGroup->rows[lastRow].size() - 1;
                    m_currentCursorColumn = lastCol;
                    return prevGroup->rows[lastRow][lastCol];
                }
            }
            return current;
        }
        case MoveRight: {
            if (column < cat->rows[row].size() - 1) {
                m_currentCursorColumn = column + 1;
                return cat->rows[row][column + 1];
            } else if (row < cat->rows.size() - 1) {
                row += 1;
                m_currentCursorColumn = 0;
                return cat->rows[row][m_currentCursorColumn];
            } else {
                int nextGroupIndex = group_index + 1;
                while (nextGroupIndex < m_groups.size()) {
                    auto nextGroup = m_groups[nextGroupIndex];
                    if (nextGroup->collapsed) {
                        nextGroupIndex++;
                        continue;
                    }
                    m_currentCursorColumn = 0;
                    return nextGroup->rows[0][0];
                }
            }
            return current;
        }
        case MoveHome: {
            m_currentCursorColumn = 0;
            return cat->rows[row][0];
        }
        case MoveEnd: {
            auto last = cat->rows[row].size() - 1;
            m_currentCursorColumn = last;
            return cat->rows[row][last];
        }
        default:
            // For unsupported cursor actions, return the current index.
            break;
    }
    return current;
}

int InstanceView::horizontalOffset() const
{
    return horizontalScrollBar()->value();
}

int InstanceView::verticalOffset() const
{
    return verticalScrollBar()->value();
}

void InstanceView::scrollContentsBy(int dx, int dy)
{
    scrollDirtyRegion(dx, dy);
    viewport()->scroll(dx, dy);
    if (state() == DragSelectingState) {
        // The press anchor is in content coordinates; the pointer stays in viewport coordinates.
        updateDragSelection(m_selectionPosition);
    }
}

void InstanceView::scrollTo(const QModelIndex& index, ScrollHint hint)
{
    if (!model() || !index.isValid() || index.model() != model())
        return;

    const QRect rect = visualRect(index);
    if (!rect.isValid()) {
        return;
    }
    if (hint == EnsureVisible && viewport()->rect().contains(rect)) {
        viewport()->update(rect);
        return;
    }

    verticalScrollBar()->setValue(verticalScrollToValue(index, rect, hint));
}

int InstanceView::verticalScrollToValue([[maybe_unused]] const QModelIndex& index, const QRect& rect, QListView::ScrollHint hint) const
{
    const QRect area = viewport()->rect();
    const bool above = (hint == QListView::EnsureVisible && rect.top() < area.top());
    const bool below = (hint == QListView::EnsureVisible && rect.bottom() > area.bottom());

    int verticalValue = verticalScrollBar()->value();
    QRect adjusted = rect.adjusted(-spacing(), -spacing(), spacing(), spacing());
    if (hint == QListView::PositionAtTop || above)
        verticalValue += adjusted.top();
    else if (hint == QListView::PositionAtBottom || below)
        verticalValue += qMin(adjusted.top(), adjusted.bottom() - area.height() + 1);
    else if (hint == QListView::PositionAtCenter)
        verticalValue += adjusted.top() - ((area.height() - adjusted.height()) / 2);
    return verticalValue;
}
