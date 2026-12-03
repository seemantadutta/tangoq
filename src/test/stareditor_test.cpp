#include "library/tabledelegates/stareditor.h"

#include <gtest/gtest.h>

#include <QMouseEvent>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QTableView>

#include "library/starrating.h"
#include "test/mixxxtest.h"

// #80: a click on the Rating cell of a row that is not selected only selects
// the row. Stars are set by a click on a row that is already selected.

namespace {

class StarEditorTest : public MixxxTest {
  protected:
    StarEditorTest()
            : m_model(2, 1) {
        m_view.setModel(&m_model);
        m_view.resize(300, 200);
        m_index = m_model.index(0, 0);
        QStyleOptionViewItem option;
        option.rect = QRect(0, 0, 100, 20);
        m_pEditor = new StarEditor(&m_view, &m_view, m_index, option, QColor());
        m_pEditor->setGeometry(option.rect);
        m_pEditor->setStarRating(StarRating(0));
    }

    void send(QEvent::Type type, Qt::MouseButton button, Qt::MouseButtons buttons) {
        const QPointF position(m_starX, 10);
        QMouseEvent event(type,
                position,
                m_pEditor->mapToGlobal(position.toPoint()),
                button,
                buttons,
                Qt::NoModifier);
        QCoreApplication::sendEvent(m_pEditor, &event);
    }

    void hoverOverAStar() {
        // Move along the cell until the hovered rating is above zero.
        for (m_starX = 1; m_starX < 100; ++m_starX) {
            send(QEvent::MouseMove, Qt::NoButton, Qt::NoButton);
            if (m_pEditor->starRating().starCount() > 0) {
                return;
            }
        }
    }

    void click() {
        send(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
    }

    QStandardItemModel m_model;
    QTableView m_view;
    QModelIndex m_index;
    StarEditor* m_pEditor{};
    int m_starX{1};
};

TEST_F(StarEditorTest, AClickOnAnUnselectedRowDoesNotRate) {
    hoverOverAStar();
    ASSERT_GT(m_pEditor->starRating().starCount(), 0);
    QSignalSpy finished(m_pEditor, &StarEditor::editingFinished);
    click();
    EXPECT_EQ(0, finished.count());
    EXPECT_EQ(0, m_pEditor->starRating().starCount());
}

TEST_F(StarEditorTest, AClickOnASelectedRowRates) {
    m_view.selectionModel()->select(m_index,
            QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    hoverOverAStar();
    const int stars = m_pEditor->starRating().starCount();
    ASSERT_GT(stars, 0);
    QSignalSpy finished(m_pEditor, &StarEditor::editingFinished);
    click();
    EXPECT_EQ(1, finished.count());
    EXPECT_EQ(stars, m_pEditor->starRating().starCount());
}

} // namespace
