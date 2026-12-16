#include <QApplication>
#include <QByteArray>
#include <QColor>
#include <QHash>
#include <QHeaderView>
#include <QHostAddress>
#include <QLabel>
#include <QMainWindow>
#include <QNetworkDatagram>
#include <QPainter>
#include <QSet>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

#include <algorithm>

namespace
{
constexpr quint16 UdpPort = 5005;
constexpr int MaximumEvents = 500;
constexpr quint64 TimelineWindowUs = 5000000;

struct TraceEvent
{
  quint64 timestampUs;
  QString name;
  int id;
  QString source;
};

struct TaskInterval
{
  int taskId;
  quint64 startUs;
  quint64 endUs;
};

QString taskName(int id)
{
  switch (id)
  {
    case 1:
      return QStringLiteral("SensorTask");
    case 2:
      return QStringLiteral("ControlTask");
    case 3:
      return QStringLiteral("LoggerTask");
    case 4:
      return QStringLiteral("CommunicationTask");
    default:
      return QStringLiteral("Task %1").arg(id);
  }
}

QColor taskColor(int id)
{
  return QColor::fromHsv((id * 67) % 360, 170, 210);
}

class TaskTimeline final : public QWidget
{
public:
  explicit TaskTimeline(QWidget *parent = nullptr)
    : QWidget(parent)
  {
    setMinimumHeight(230);
    setMinimumWidth(720);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  }

  void setEvents(const QVector<TraceEvent> &events)
  {
    events_ = events;
    update();
  }

protected:
  void paintEvent(QPaintEvent *) override
  {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette().base());
    painter.setPen(palette().text().color());
    painter.drawText(QRect(12, 6, width() - 24, 24),
                     QStringLiteral("Task execution timeline — last 5 seconds"));

    if (events_.isEmpty())
    {
      painter.setPen(palette().mid().color());
      painter.drawText(rect().adjusted(12, 30, -12, -12), Qt::AlignCenter,
                       QStringLiteral("Waiting for trace events..."));
      return;
    }

    quint64 firstTimestamp = events_.first().timestampUs;
    quint64 latestTimestamp = firstTimestamp;
    QVector<int> taskIds = {1, 2, 3, 4};
    int gapCount = 0;
    for (const TraceEvent &event : events_)
    {
      firstTimestamp = qMin(firstTimestamp, event.timestampUs);
      latestTimestamp = qMax(latestTimestamp, event.timestampUs);
      if (event.name == QStringLiteral("GAP"))
        ++gapCount;
      if ((event.name == QStringLiteral("SWITCH_IN") ||
           event.name == QStringLiteral("SWITCH_OUT")) &&
          !taskIds.contains(event.id))
      {
        taskIds.append(event.id);
      }
    }
    std::sort(taskIds.begin(), taskIds.end());

    const quint64 rangeStart =
        latestTimestamp > TimelineWindowUs
            ? qMax(firstTimestamp, latestTimestamp - TimelineWindowUs)
            : firstTimestamp;
    const quint64 rangeEnd = qMax(latestTimestamp, rangeStart + 1U);
    const int timerLane = taskIds.size();
    const int laneCount = taskIds.size() + 1;
    const QRect plot = rect().adjusted(152, 48, -18, -28);
    if (plot.width() <= 0 || plot.height() <= 0)
      return;

    const auto timeX = [&plot, rangeStart, rangeEnd](quint64 timestamp) {
      const quint64 clamped = qBound(rangeStart, timestamp, rangeEnd);
      const double fraction =
          static_cast<double>(clamped - rangeStart) /
          static_cast<double>(rangeEnd - rangeStart);
      return plot.left() + static_cast<int>(fraction * plot.width());
    };
    const int laneHeight = qMax(1, plot.height() / laneCount);

    for (int lane = 0; lane < laneCount; ++lane)
    {
      const int y = plot.top() + lane * laneHeight;
      const QRect laneRect(plot.left(), y, plot.width(), laneHeight);
      painter.fillRect(laneRect, lane % 2 == 0 ? palette().alternateBase()
                                                : palette().base());
      painter.setPen(QPen(palette().mid().color(), 1));
      painter.drawLine(plot.left(), laneRect.bottom(), plot.right(),
                       laneRect.bottom());

      const bool isTimerLane = lane == timerLane;
      const QString label = isTimerLane
                                ? QStringLiteral("TIM7 interrupt")
                                : taskName(taskIds[lane]);
      const QColor color = isTimerLane ? QColor(190, 65, 65)
                                       : taskColor(taskIds[lane]);
      painter.fillRect(QRect(12, y + laneHeight / 2 - 5, 10, 10), color);
      painter.setPen(palette().text().color());
      painter.drawText(QRect(30, y, 116, laneHeight),
                       Qt::AlignVCenter | Qt::AlignLeft, label);
    }

    painter.setPen(QPen(palette().mid().color(), 1, Qt::DotLine));
    for (int tick = 0; tick <= 5; ++tick)
    {
      const quint64 timestamp =
          rangeStart + (rangeEnd - rangeStart) * static_cast<quint64>(tick) / 5U;
      const int x = timeX(timestamp);
      painter.drawLine(x, plot.top(), x, plot.bottom());
      const double seconds =
          static_cast<double>(timestamp) -
          static_cast<double>(latestTimestamp);
      painter.setPen(palette().text().color());
      painter.drawText(QRect(x - 35, height() - 22, 70, 18),
                       Qt::AlignHCenter,
                       QStringLiteral("%1 s").arg(seconds / 1000000.0, 0, 'f', 1));
      painter.setPen(QPen(palette().mid().color(), 1, Qt::DotLine));
    }

    if (gapCount > 0)
    {
      painter.setPen(QColor(180, 45, 45));
      painter.drawText(
          QRect(12, 28, width() - 24, 17),
          QStringLiteral("%1 trace gap(s) received; displayed intervals may be incomplete")
              .arg(gapCount));
    }

    QVector<TraceEvent> orderedEvents = events_;
    std::stable_sort(orderedEvents.begin(), orderedEvents.end(),
                     [](const TraceEvent &left, const TraceEvent &right) {
                       return left.timestampUs < right.timestampUs;
                     });

    QVector<TaskInterval> intervals;
    QHash<int, quint64> activeTasks;
    for (const TraceEvent &event : orderedEvents)
    {
      if (event.name == QStringLiteral("GAP"))
      {
        activeTasks.clear();
      }
      else if (event.name == QStringLiteral("SWITCH_IN"))
      {
        if (activeTasks.contains(event.id))
          intervals.append({event.id, activeTasks.value(event.id), event.timestampUs});
        activeTasks.insert(event.id, event.timestampUs);
      }
      else if (event.name == QStringLiteral("SWITCH_OUT") &&
               activeTasks.contains(event.id))
      {
        intervals.append({event.id, activeTasks.value(event.id), event.timestampUs});
        activeTasks.remove(event.id);
      }
    }
    for (auto it = activeTasks.cbegin(); it != activeTasks.cend(); ++it)
      intervals.append({it.key(), it.value(), latestTimestamp});

    for (const TaskInterval &interval : intervals)
    {
      const int lane = taskIds.indexOf(interval.taskId);
      if (lane < 0 || interval.endUs < rangeStart ||
          interval.startUs > rangeEnd)
        continue;
      const int startX = timeX(interval.startUs);
      const int endX = timeX(interval.endUs);
      const int y = plot.top() + lane * laneHeight + 5;
      painter.fillRect(QRect(qMin(startX, endX), y,
                             qMax(1, qAbs(endX - startX)),
                             qMax(1, laneHeight - 10)),
                       taskColor(interval.taskId));
    }

    painter.setPen(QPen(QColor(190, 65, 65), 1));
    painter.setBrush(QColor(190, 65, 65));
    for (const TraceEvent &event : orderedEvents)
    {
      if (event.name == QStringLiteral("TIMER_ISR") &&
          event.timestampUs >= rangeStart && event.timestampUs <= rangeEnd)
      {
        const int x = timeX(event.timestampUs);
        const int y = plot.top() + timerLane * laneHeight + laneHeight / 2;
        painter.drawLine(x, y - 6, x, y + 6);
        painter.drawEllipse(QPoint(x, y), 3, 3);
      }
    }

    painter.setPen(QPen(palette().mid().color(), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(plot);
  }

private:
  QVector<TraceEvent> events_;
};
}

class TraceViewer final : public QMainWindow
{
public:
  TraceViewer()
    : socket_(new QUdpSocket(this)),
      table_(new QTableWidget(this)),
      taskTimeline_(new TaskTimeline(this))
  {
    setWindowTitle(QStringLiteral("CSI4900 UDP Trace Viewer"));
    resize(1120, 760);

    auto *description = new QLabel(
        QStringLiteral("Live trace events received on UDP port %1.")
            .arg(UdpPort),
        this);

    table_->setColumnCount(4);
    table_->setHorizontalHeaderLabels(
        {QStringLiteral("Timestamp (us)"), QStringLiteral("Event"),
         QStringLiteral("Task / Source"), QStringLiteral("Sender")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    splitter->addWidget(taskTimeline_);
    splitter->addWidget(table_);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({390, 330});

    auto *layout = new QVBoxLayout;
    layout->addWidget(description);
    layout->addWidget(splitter);

    auto *central = new QWidget(this);
    central->setLayout(layout);
    setCentralWidget(central);

    if (!socket_->bind(QHostAddress::AnyIPv4, UdpPort))
    {
      statusBar()->showMessage(
          QStringLiteral("Could not listen on UDP port %1: %2")
              .arg(UdpPort)
              .arg(socket_->errorString()));
      return;
    }

    connect(socket_, &QUdpSocket::readyRead, this, [this] {
      receivePendingDatagrams();
    });
    updateStatus();
  }

private:
  void updateStatus()
  {
    statusBar()->showMessage(
        QStringLiteral("Listening on UDP %1 | received: %2 | invalid: %3")
            .arg(UdpPort)
            .arg(receivedCount_)
            .arg(invalidCount_));
  }

  bool parseEvent(const QByteArray &datagram, TraceEvent *event) const
  {
    const QList<QByteArray> fields = datagram.trimmed().split(',');
    if (fields.size() != 3)
      return false;

    bool timestampValid = false;
    const qulonglong timestamp = fields[0].toULongLong(&timestampValid);
    if (!timestampValid)
      return false;

    const QByteArray eventName = fields[1];
    bool idValid = false;
    const int id = fields[2].toInt(&idValid);
    if (!idValid)
      return false;

    if (eventName == "SWITCH_IN" || eventName == "SWITCH_OUT")
    {
      if (id < 1)
        return false;
    }
    else if (eventName == "TIMER_ISR")
    {
      if (id != 1)
        return false;
    }
    else if (eventName == "GAP")
    {
      if (id != -1)
        return false;
    }
    else
    {
      return false;
    }

    event->timestampUs = timestamp;
    event->name = QString::fromLatin1(eventName);
    event->id = id;
    return true;
  }

  void receivePendingDatagrams()
  {
    while (socket_->hasPendingDatagrams())
    {
      const QNetworkDatagram datagram = socket_->receiveDatagram();
      TraceEvent event{};
      if (!parseEvent(datagram.data(), &event))
      {
        ++invalidCount_;
        updateStatus();
        continue;
      }

      event.source = QStringLiteral("%1:%2")
                         .arg(datagram.senderAddress().toString())
                         .arg(datagram.senderPort());
      events_.append(event);
      if (events_.size() > MaximumEvents)
        events_.removeFirst();

      table_->insertRow(0);
      table_->setItem(0, 0,
                      new QTableWidgetItem(QString::number(event.timestampUs)));
      table_->setItem(0, 1, new QTableWidgetItem(event.name));
      table_->setItem(
          0, 2,
          new QTableWidgetItem(
              event.name == QStringLiteral("TIMER_ISR")
                  ? QStringLiteral("TIM7 timer")
                  : event.id == -1 ? QStringLiteral("-") : taskName(event.id)));
      table_->setItem(0, 3, new QTableWidgetItem(event.source));

      while (table_->rowCount() > MaximumEvents)
        table_->removeRow(table_->rowCount() - 1);

      ++receivedCount_;
      taskTimeline_->setEvents(events_);
      updateStatus();
    }
  }

  QUdpSocket *socket_;
  QTableWidget *table_;
  TaskTimeline *taskTimeline_;
  QVector<TraceEvent> events_;
  quint64 receivedCount_ = 0;
  quint64 invalidCount_ = 0;
};

int main(int argc, char *argv[])
{
  QApplication application(argc, argv);
  TraceViewer viewer;
  viewer.show();
  return application.exec();
}
