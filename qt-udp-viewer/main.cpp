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
#include <cstdio>
#include <limits>
#include <QStringList>
extern "C" {
#include "trace_metrics_v2.h"
}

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
  QString session;
  quint64 sequence = 0;
  bool sequenced = false;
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
    case 5:
      return QStringLiteral("IdleTask");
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
      if (event.name == QStringLiteral("GAP") || event.name == QStringLiteral("TRACE_LOSS"))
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
    int activeTask = -1, isrDepth = 0;
    quint64 previous = orderedEvents.first().timestampUs;
    for (const TraceEvent &event : orderedEvents)
    {
      const bool gap = event.name == "GAP" || event.name == "TRACE_LOSS";
      if (!gap && activeTask >= 0 && isrDepth == 0 && event.timestampUs > previous)
        intervals.append({activeTask, previous, event.timestampUs});
      if (gap) { activeTask = -1; isrDepth = 0; }
      else if (event.name == "SWITCH_IN") activeTask = event.id;
      else if (event.name == "SWITCH_OUT") activeTask = -1;
      else if (event.name == "ISR_ENTER") ++isrDepth;
      else if (event.name == "ISR_EXIT") { if (isrDepth > 0) --isrDepth; else activeTask = -1; }
      previous = event.timestampUs;
    }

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
      if ((event.name == QStringLiteral("TIMER_ISR") || event.name == "ISR_ENTER" || event.name == "ISR_EXIT") &&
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
    metricsLabel_ = new QLabel(this);
    metricsLabel_->setWordWrap(true);
    metricsLabel_->setTextFormat(Qt::PlainText);
    layout->addWidget(metricsLabel_);
#ifdef Q_OS_WIN
    metricsOutput_ = std::fopen("NUL", "w");
#else
    metricsOutput_ = std::fopen("/dev/null", "w");
#endif
    resetMetrics();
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
  ~TraceViewer() override { if(metricsOutput_) std::fclose(metricsOutput_); }

private:
  void resetMetrics()
  {
    if (!metricsOutput_) { metricsLabel_->setText("R2 output sink unavailable"); return; }
    m2_init(&metrics_, metricsOutput_, 100000U);
    m2_enable_live_switch_mode(&metrics_);
    m2_config_idle(&metrics_, 5);
    for(int id=1; id<M2_MAX_TASKS; ++id) if(id!=5) m2_config_task(&metrics_,id);
    m2_config_isr(&metrics_,7,std::numeric_limits<quint64>::max());
    legacyMarkers_=0;
  }
  void feedMetrics(const TraceEvent &event)
  {
    if(!metricsOutput_)return;
    m2_event v{}; v.ts=event.timestampUs; v.id=event.id;
    if(event.name=="TRACE_LOSS" || event.name=="GAP") { v.type=M2_GAP; v.id=-1; }
    else if(event.name=="TIMER_ISR") { ++legacyMarkers_; v.type=M2_GAP; v.id=-1; }
    else if(m2_parse_type(event.name.toLatin1().constData(), &v.type)!=0) return;
    if(metrics_.started && (v.ts<metrics_.previous || v.ts-metrics_.previous>60000000ULL)) {
      resetMetrics(); ++clockResets_; }
    m2_feed(&metrics_, &v);
  }
  void updateMetrics()
  {
    if(!metricsOutput_)return;
    const quint64 elapsed=metrics_.started?metrics_.previous-metrics_.first:0;
    const auto &isr=metrics_.isrs[7];
    const double busy=elapsed?100.0*double(metrics_.task_total+metrics_.isr_total)/double(elapsed):0.0;
    const double unknown=elapsed?100.0*double(metrics_.unknown_total)/double(elapsed):0.0;
    QStringList tasks;
    for(int id=1;id<M2_MAX_TASKS;++id) if(id!=5 && (id<=4 || metrics_.tasks[id].cpu_us))
      tasks << QString("%1: %2 us").arg(taskName(id)).arg(metrics_.tasks[id].cpu_us);
    metricsLabel_->setText(QString("R2 observed CPU | busy lower bound %1% | unknown %2% | idle %3 us\n"
      "TIM7 paired calls %4 | mean %5 us | max %6 us | incomplete/open %7 | gaps %8 | warnings %9\n%10%11 | ISR CPU: %12 us")
      .arg(busy,0,'f',2).arg(unknown,0,'f',2).arg(metrics_.idle_total).arg(isr.calls)
      .arg(isr.calls?double(isr.inclusive_us)/double(isr.calls):0.0,0,'f',2)
      .arg(isr.max_us).arg(isr.incomplete+quint64(metrics_.depth)).arg(metrics_.gaps).arg(metrics_.warnings)
      .arg(tasks.join(" | ")).arg(legacyMarkers_?" | Legacy ISR markers: duration unavailable":"").arg(metrics_.isr_total));
  }
  void updateStatus()
  {
    statusBar()->showMessage(
        QStringLiteral("UDP %1 | valid %2 | invalid %3 | missing at arrival %4 | late/duplicate %5 | clock resets %6 | %7")
            .arg(UdpPort).arg(receivedCount_).arg(invalidCount_).arg(missingCount_).arg(lateCount_).arg(clockResets_)
            .arg(session_.isEmpty()?"unsequenced / waiting":"sequenced"));
    updateMetrics();
  }

  bool parseEvent(const QByteArray &datagram, TraceEvent *event) const
  {
    const QList<QByteArray> fields = datagram.trimmed().split(',');
    if (fields.size() != 3 && fields.size() != 5)
      return false;
    if(fields.size()==5) {
      bool ok=false; event->sequence=fields[4].toULongLong(&ok);
      if(!ok || event->sequence==0 || fields[3].isEmpty() || fields[3].size()>63)return false;
      event->session=QString::fromLatin1(fields[3]); event->sequenced=true;
    }

    bool timestampValid = false;
    const qulonglong timestamp = fields[0].toULongLong(&timestampValid);
    if (!timestampValid)
      return false;

    const QByteArray eventName = fields[1];
    bool idValid = false;
    const int id = fields[2].toInt(&idValid);
    if (!idValid)
      return false;

    if (eventName == "SWITCH_IN" || eventName == "SWITCH_OUT" || eventName == "CYCLE_BEGIN" || eventName == "CYCLE_END")
    {
      if (id < 1)
        return false;
    }
    else if (eventName == "ISR_ENTER" || eventName == "ISR_EXIT")
    {
      if (id != 7) return false;
    }
    else if (eventName == "TRACE_LOSS")
    {
      if (id < 1) return false;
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

  void appendEvent(const TraceEvent &event)
  {
    events_.append(event);
    if(events_.size()>MaximumEvents) events_.removeFirst();
    feedMetrics(event);
  }
  void insertGap(quint64 timestamp)
  {
    TraceEvent gap{};gap.timestampUs=timestamp;gap.name="GAP";gap.id=-1;
    appendEvent(gap);
  }
  bool acceptEvent(const TraceEvent &event)
  {
    if(event.sequenced)
    {
      if(event.session!=session_)
      {
        if(retiredSessions_.contains(event.session)) { ++lateCount_; return false; }
        if(!session_.isEmpty()) retiredSessions_.insert(session_);
        session_=event.session; lastSequence_=0; events_.clear(); table_->setRowCount(0); resetMetrics();
      }
      if(lastSequence_ && event.sequence<=lastSequence_) { ++lateCount_; return false; }
      bool missing=lastSequence_ && event.sequence-lastSequence_>1;
      if(missing) missingCount_+=event.sequence-lastSequence_-1;
      lastSequence_=event.sequence;
      if(!events_.isEmpty() && event.timestampUs<events_.last().timestampUs)
      {
        ++invalidCount_; insertGap(events_.last().timestampUs); return false;
      }
      if(missing) insertGap(event.timestampUs);
    }
    else
    {
      if(!session_.isEmpty()) { ++invalidCount_; return false; }
      if(!events_.isEmpty() && event.timestampUs<events_.last().timestampUs)
      { ++invalidCount_; insertGap(events_.last().timestampUs); return false; }
    }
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
      if(!acceptEvent(event)) { taskTimeline_->setEvents(events_); updateStatus(); continue; }
      appendEvent(event);
      if (events_.size() > MaximumEvents)
        events_.removeFirst();

      table_->insertRow(0);
      table_->setItem(0, 0,
                      new QTableWidgetItem(QString::number(event.timestampUs)));
      table_->setItem(0, 1, new QTableWidgetItem(event.name));
      table_->setItem(
          0, 2,
          new QTableWidgetItem(
              (event.name == "TIMER_ISR" || event.name == "ISR_ENTER" || event.name == "ISR_EXIT") ? QStringLiteral("TIM7 timer") : event.name == "TRACE_LOSS" ? QString("Dropped total: %1").arg(event.id) : event.id == -1 ? QStringLiteral("-") : taskName(event.id)));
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
  quint64 missingCount_=0,lateCount_=0,lastSequence_=0,clockResets_=0,legacyMarkers_=0;
  QString session_;
  QSet<QString> retiredSessions_;
  QLabel *metricsLabel_=nullptr;
  FILE *metricsOutput_=nullptr;
  m2_engine metrics_{};
};

int main(int argc, char *argv[])
{
  QApplication application(argc, argv);
  TraceViewer viewer;
  viewer.show();
  return application.exec();
}
