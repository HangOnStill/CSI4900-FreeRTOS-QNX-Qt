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
#include <QPushButton>
#include <QComboBox>
#include <QHBoxLayout>
#include <QFile>
#include <QFileDialog>
#include <QTimer>
#include <QElapsedTimer>
#include <QMessageBox>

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
  qint64 arrivalNs = -1;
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

  void setWindowUs(quint64 us){windowUs_=us;update();}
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
                     QStringLiteral("Observed task / ISR execution — %1 s window").arg(double(windowUs_)/1000000.0,0,'g',3));

    if (events_.isEmpty())
    {
      painter.setPen(palette().mid().color());
      painter.drawText(rect().adjusted(12, 30, -12, -12), Qt::AlignCenter,
                       QStringLiteral("Waiting for trace events..."));
      return;
    }

    quint64 firstTimestamp = events_.first().timestampUs;
    quint64 latestTimestamp = firstTimestamp;
    QVector<int> taskIds = {1, 2, 3, 4, 5};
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
        latestTimestamp > windowUs_
            ? qMax(firstTimestamp, latestTimestamp - windowUs_)
            : firstTimestamp;
    const quint64 rangeEnd = qMax(latestTimestamp, rangeStart + 1U);
    const int timerLane = taskIds.size();
    const int timer2Lane=timerLane+1;
    const int laneCount = taskIds.size() + 2;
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

      const bool isTimerLane = lane >= timerLane;
      const QString label = isTimerLane
                                ? (lane==timerLane?QStringLiteral("TIM7 interrupt"):QStringLiteral("TIM2 interrupt"))
                                : taskName(taskIds[lane]);
      const QColor color = isTimerLane ? (lane==timerLane?QColor(190,65,65):QColor(155,85,150))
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

    QVector<TaskInterval> intervals,isrIntervals,blockedIntervals,unknownIntervals;
    QVector<int> stack;
    QHash<int,quint64> blocked;
    int activeTask=-1;
    quint64 previous=orderedEvents.first().timestampUs;
    for(const TraceEvent &event:orderedEvents)
    {
      const bool gap=event.name=="GAP" || event.name=="TRACE_LOSS" || event.name=="TIMER_ISR";
      if(event.timestampUs>previous){
        if(gap || (activeTask<0 && stack.isEmpty()))
          unknownIntervals.append({-1,previous,event.timestampUs});
        else if(!stack.isEmpty())
          isrIntervals.append({stack.last(),previous,event.timestampUs});
        else
          intervals.append({activeTask,previous,event.timestampUs});
      }
      if(gap){activeTask=-1;stack.clear();blocked.clear();}
      else if(event.name=="SWITCH_IN")activeTask=event.id;
      else if(event.name=="SWITCH_OUT")activeTask=-1;
      else if(event.name=="ISR_ENTER")stack.append(event.id);
      else if(event.name=="ISR_EXIT"){
        if(!stack.isEmpty() && stack.last()==event.id)stack.removeLast();
        else {stack.clear();activeTask=-1;}
      }else if(event.name=="BLOCK")blocked.insert(event.id,event.timestampUs);
      else if(event.name=="UNBLOCK" && blocked.contains(event.id)){
        blockedIntervals.append({event.id,blocked.take(event.id),event.timestampUs});
      }
      previous=event.timestampUs;
    }
    for(const auto &interval:unknownIntervals){
      int x1=timeX(interval.startUs),x2=timeX(interval.endUs);
      if(x2>x1)painter.fillRect(QRect(x1,plot.top(),x2-x1,plot.height()),QColor(180,60,60,26));
    }
    for(const auto &interval:blockedIntervals){
      const int lane=taskIds.indexOf(interval.taskId);
      if(lane<0 || interval.endUs<rangeStart || interval.startUs>rangeEnd)continue;
      int x1=timeX(interval.startUs),x2=timeX(interval.endUs);
      painter.fillRect(QRect(x1,plot.top()+lane*laneHeight+1,qMax(1,x2-x1),qMax(1,laneHeight-2)),
                       QBrush(QColor(180,125,45,150),Qt::BDiagPattern));
    }
    for(const auto &interval:isrIntervals){
      int lane=interval.taskId==2?timer2Lane:timerLane;
      if(interval.endUs<rangeStart || interval.startUs>rangeEnd)continue;
      int x1=timeX(interval.startUs),x2=timeX(interval.endUs);
      painter.fillRect(QRect(x1,plot.top()+lane*laneHeight+5,qMax(1,x2-x1),qMax(1,laneHeight-10)),
                       lane==timer2Lane?QColor(155,85,150):QColor(190,65,65));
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
        const int y = plot.top() + (event.id==2?timer2Lane:timerLane)*laneHeight + laneHeight / 2;
        painter.drawLine(x, y - 6, x, y + 6);
        painter.drawEllipse(QPoint(x, y), 3, 3);
      }
    }

    for(const auto &event:orderedEvents){
      if(event.timestampUs<rangeStart || event.timestampUs>rangeEnd)continue;
      const int lane=taskIds.indexOf(event.id);
      if(lane<0)continue;
      const int x=timeX(event.timestampUs),y=plot.top()+lane*laneHeight;
      if(event.name=="DEADLINE_MISS" || event.name=="RELEASE_JITTER"){
        painter.setPen(QPen(QColor(175,25,25),2));painter.drawLine(x,y,x,y+laneHeight);
      }else if(event.name=="MUTEX_TAKE" || event.name=="MUTEX_GIVE"){
        painter.setPen(QColor(160,100,20));painter.drawText(QRect(x-6,y,12,laneHeight),Qt::AlignCenter,event.name=="MUTEX_TAKE"?"T":"G");
      }
    }
    painter.setPen(QPen(palette().mid().color(), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(plot);
  }

private:
  QVector<TraceEvent> events_;
  quint64 windowUs_=TimelineWindowUs;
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
    displayClock_.start();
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
    auto *controls=new QHBoxLayout;
    auto *pause=new QPushButton("Pause",this);pause->setCheckable(true);
    auto *zoom=new QComboBox(this);
    zoom->addItems({"0.25 s","1 s","5 s","10 s"});zoom->setCurrentIndex(2);
    auto *clear=new QPushButton("Clear",this);
    auto *record=new QPushButton("Record CSV",this);
    auto *replay=new QPushButton("Replay CSV",this);
    controls->addWidget(pause);controls->addWidget(zoom);controls->addWidget(clear);
    controls->addWidget(record);controls->addWidget(replay);controls->addStretch();
    layout->addLayout(controls);
    connect(pause,&QPushButton::toggled,this,[this,pause](bool on){
      paused_=on;pause->setText(on?"Resume":"Pause");if(!on)dirty_=true;
      if(replaying_ && !on)replayClock_.restart();
      if(replaying_ && on)replayOffset_+=quint64(qMax<qint64>(0,replayClock_.elapsed()))*1000ULL;
    });
    connect(zoom,qOverload<int>(&QComboBox::currentIndexChanged),this,[this](int i){
      static const quint64 windows[]={250000,1000000,5000000,10000000};
      if(i>=0&&i<4)taskTimeline_->setWindowUs(windows[i]);
    });
    connect(clear,&QPushButton::clicked,this,[this]{
      events_.clear();table_->setRowCount(0);resetMetrics();taskTimeline_->setEvents(events_);dirty_=true;
    });
    recordButton_=record;replayButton_=replay;
    connect(record,&QPushButton::clicked,this,[this]{toggleRecording();});
    connect(replay,&QPushButton::clicked,this,[this]{toggleReplay();});
    qnxLabel_=new QLabel("QNX metrics: waiting for source snapshot",this);
    qnxLabel_->setWordWrap(true);qnxLabel_->setTextFormat(Qt::PlainText);
    layout->addWidget(qnxLabel_);
    auto *refresh=new QTimer(this);refresh->setInterval(100);
    connect(refresh,&QTimer::timeout,this,[this]{
      if(replaying_&&!paused_)replayTick();
      if(dirty_&&!paused_)refreshDisplay();
    });refresh->start();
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
  ~TraceViewer() override { if(recordFile_.isOpen())recordFile_.close(); if(metricsOutput_) std::fclose(metricsOutput_); }

private:
  void resetMetrics()
  {
    if (!metricsOutput_) { metricsLabel_->setText("R2 output sink unavailable"); return; }
    m2_init(&metrics_, metricsOutput_, 100000U);
    m2_config_live_defaults(&metrics_);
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
    quint64 misses[5]={},jitters[5]={};
    for(int i=1;i<=4;i++){misses[i]=metrics_.tasks[i].deadline_misses;jitters[i]=metrics_.tasks[i].jitter_warnings;}
    (void)m2_feed(&metrics_, &v);
    for(int i=1;i<=4;i++){
      if(metrics_.tasks[i].deadline_misses>misses[i]){
        TraceEvent w=event;w.arrivalNs=-1;w.name="DEADLINE_MISS";w.id=i;events_.append(w);
      }
      if(metrics_.tasks[i].jitter_warnings>jitters[i]){
        TraceEvent w=event;w.arrivalNs=-1;w.name="RELEASE_JITTER";w.id=i;events_.append(w);
      }
    }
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
    QString summary=QString("R2 observed CPU | busy lower bound %1% | unknown %2% | idle %3 us\n"
      "TIM7 paired calls %4 | mean %5 us | max %6 us | incomplete/open %7 | gaps %8 | warnings %9\n%10%11 | ISR CPU: %12 us")
      .arg(busy,0,'f',2).arg(unknown,0,'f',2).arg(metrics_.idle_total).arg(isr.calls)
      .arg(isr.calls?double(isr.inclusive_us)/double(isr.calls):0.0,0,'f',2)
      .arg(isr.max_us).arg(isr.incomplete+quint64(metrics_.depth)).arg(metrics_.gaps).arg(metrics_.warnings)
      .arg(tasks.join(" | ")).arg(legacyMarkers_?" | Legacy ISR markers: duration unavailable":"").arg(metrics_.isr_total);
    summary+=QString("\nReceiver-to-widget update: %1 samples | avg %2 ms | max %3 ms (excludes source/network/compositor)").arg(displaySamples_).arg(displaySamples_?double(displayDelaySumNs_)/double(displaySamples_)/1000000.0:0.0,0,'f',2).arg(double(displayDelayMaxNs_)/1000000.0,0,'f',2);
    const auto &other=metrics_.isrs[2];
    summary+=QString("\nTIM2 paired calls %1 | mean %2 us | max %3 us").arg(other.calls).arg(other.calls?double(other.inclusive_us)/double(other.calls):0.0,0,'f',2).arg(other.max_us);
    for(int id=1;id<=4;id++){
      const auto &t=metrics_.tasks[id];
      summary+=QString("\n%1 | jobs %2 | avg CPU %3 us | avg response %4 us | max jitter %5 us | avg blocked %6 us | deadline misses %7 | invalid %8")
       .arg(taskName(id)).arg(t.jobs).arg(t.jobs?QString::number(t.total_job_cpu_us/t.jobs):"n/a")
       .arg(t.jobs?QString::number(t.total_response_us/t.jobs):"n/a")
       .arg(t.jitter_samples?QString::number(t.max_jitter_us):"n/a")
       .arg(t.jobs?QString::number(t.total_block_us/t.jobs):"n/a").arg(t.deadline_misses).arg(t.invalid_jobs);
    }
    metricsLabel_->setText(summary);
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

    if (eventName == "SWITCH_IN" || eventName == "SWITCH_OUT" || eventName == "CYCLE_BEGIN" || eventName == "CYCLE_END" || eventName=="RELEASE" || eventName=="COMPLETE" || eventName=="BLOCK" || eventName=="UNBLOCK" || eventName=="MUTEX_TAKE" || eventName=="MUTEX_GIVE")
    {
      if (id < 1)
        return false;
    }
    else if (eventName == "ISR_ENTER" || eventName == "ISR_EXIT")
    {
      if (id != 7 && id != 2) return false;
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
    if(recordFile_.isOpen()&&!replaying_){
      const QByteArray line=QByteArray::number(event.timestampUs)+","+event.name.toLatin1()+","+QByteArray::number(event.id)+"\n";
      if(recordFile_.write(line)!=line.size()){recordFile_.close();recordButton_->setText("Record CSV");statusBar()->showMessage("Recording write failed");}
    }
    feedMetrics(event);
    while(events_.size()>MaximumEvents)events_.removeFirst();
    dirty_=true;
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
        if(!session_.isEmpty()) {
          if(retiredSessions_.size()>=64)retiredSessions_.clear();
          retiredSessions_.insert(session_);
          if(recordFile_.isOpen()){recordFile_.close();recordButton_->setText("Record CSV");}
        }
        session_=event.session;lastSequence_=0;lastTimestampValid_=false;qnxSequence_=0;qnxSummary_.clear();qnxTaskSummary_.clear();
        events_.clear();table_->setRowCount(0);resetMetrics();
        qnxLabel_->setText("QNX metrics: waiting for source snapshot");
      }
      if(lastSequence_ && event.sequence<=lastSequence_) { ++lateCount_; return false; }
      bool missing=lastSequence_ && event.sequence-lastSequence_>1;
      if(missing) missingCount_+=event.sequence-lastSequence_-1;
      lastSequence_=event.sequence;
      if(lastTimestampValid_ && event.timestampUs<lastTimestamp_)
      {
        ++invalidCount_; insertGap(lastTimestamp_); return false;
      }
      if(missing) insertGap(event.timestampUs);
    }
    else
    {
      if(!session_.isEmpty()) { ++invalidCount_; return false; }
      if(lastTimestampValid_ && event.timestampUs<lastTimestamp_)
      { ++invalidCount_; insertGap(lastTimestamp_); return false; }
    }
    lastTimestamp_=event.timestampUs;lastTimestampValid_=true;
    return true;
  }
  void toggleRecording(){
    if(recordFile_.isOpen()){recordFile_.close();recordButton_->setText("Record CSV");return;}
    if(replaying_)return;
    const QString path=QFileDialog::getSaveFileName(this,"Record normalized events",QString(),"CSV files (*.csv)");
    if(path.isEmpty())return;
    recordFile_.setFileName(path);
    if(!recordFile_.open(QIODevice::WriteOnly|QIODevice::Text)){QMessageBox::warning(this,"Recording",recordFile_.errorString());return;}
    recordFile_.write("# timestamp_us,EVENT,id; one source session\n");recordButton_->setText("Stop recording");
  }
  void stopReplay(){
    replayFile_.close();replaying_=false;pendingReplay_=false;replayButton_->setText("Replay CSV");
    events_.clear();session_.clear();retiredSessions_.clear();lastSequence_=0;lastTimestampValid_=false;
    resetMetrics();dirty_=true;
  }
  void toggleReplay(){
    if(replaying_){stopReplay();return;}
    if(recordFile_.isOpen()){recordFile_.close();recordButton_->setText("Record CSV");}
    const QString path=QFileDialog::getOpenFileName(this,"Replay normalized events",QString(),"CSV files (*.csv)");
    if(path.isEmpty())return;
    replayFile_.setFileName(path);
    if(!replayFile_.open(QIODevice::ReadOnly|QIODevice::Text)){QMessageBox::warning(this,"Replay",replayFile_.errorString());return;}
    qnxSummary_.clear();qnxTaskSummary_.clear();qnxSequence_=0;replaying_=true;pendingReplay_=false;firstReplay_=true;replayOffset_=0;
    events_.clear();session_.clear();lastTimestampValid_=false;resetMetrics();
    qnxLabel_->setText("Offline replay — QNX snapshots not used");
    replayClock_.start();replayButton_->setText("Stop replay");dirty_=true;
  }
  void replayTick(){
    for(int n=0;n<1000;n++){
      if(!pendingReplay_){
        if(replayFile_.atEnd()){
          replayFile_.close();replaying_=false;replayButton_->setText("Replay CSV");
          session_.clear();lastSequence_=0;lastTimestampValid_=false;
          qnxLabel_->setText("Replay completed; waiting for live source");liveAfterReplay_=true;
          dirty_=true;return;
        }
        QByteArray line=replayFile_.readLine(512);
        if(line.startsWith('#')||line.trimmed().isEmpty())continue;
        replayEvent_=TraceEvent{};
        if(!parseEvent(line,&replayEvent_) || replayEvent_.sequenced){++invalidCount_;continue;}
        if(firstReplay_){firstReplay_=false;replayFirstTs_=replayEvent_.timestampUs;replayClock_.restart();}
        if(replayEvent_.timestampUs<replayFirstTs_ || (lastTimestampValid_ && replayEvent_.timestampUs<lastTimestamp_)){++invalidCount_;continue;}
        replayEvent_.source="Recorded CSV";pendingReplay_=true;
      }
      const quint64 elapsed=replayOffset_+quint64(qMax<qint64>(0,replayClock_.elapsed()))*1000ULL;
      if(replayEvent_.timestampUs-replayFirstTs_>elapsed)return;
      lastTimestamp_=replayEvent_.timestampUs;lastTimestampValid_=true;
      appendEvent(replayEvent_);pendingReplay_=false;
    }
  }
  bool consumeQnxMetrics(const QByteArray &data){
    const auto f=data.trimmed().split(',');
    if(f.isEmpty() || (f[0]!="M2"&&f[0]!="M2_TASK"))return false;
    if(session_.isEmpty()||f.size()<3||QString::fromLatin1(f[1])!=session_)return true;
    bool ok=false;const quint64 seq=f[2].toULongLong(&ok);
    if(!ok||seq<qnxSequence_)return true;
    if(f[0]=="M2"&&f.size()==10){
      quint64 v[7]={};
      for(int i=0;i<7;i++){v[i]=f[i+3].toULongLong(&ok);if(!ok)return true;}
      if(v[1]>v[0] || v[2]>v[0]-v[1] || v[3]>v[0]-v[1]-v[2] || v[4]!=v[0]-v[1]-v[2]-v[3])return true;
      qnxSequence_=seq;
      qnxSummary_=QString("QNX source metrics at event %1 | elapsed %2 us | task %3 | ISR %4 | idle %5 | unknown %6 | warnings %7 | deadline misses %8")
          .arg(seq).arg(v[0]).arg(v[1]).arg(v[2]).arg(v[3]).arg(v[4]).arg(v[5]).arg(v[6]);
      dirty_=true;
    }else if(f[0]=="M2_TASK"&&f.size()==11){
      int id=f[3].toInt(&ok);if(!ok||id<1||id>4)return true;
      quint64 v[7]={};
      for(int i=0;i<7;i++){v[i]=f[i+4].toULongLong(&ok);if(!ok)return true;}
      qnxTaskSummary_[id]=QString("%1 source @ %5: %2 completed jobs; avg response %3 us; deadline misses %4")
        .arg(taskName(id)).arg(v[0]).arg(v[0]?QString::number(v[2]/v[0]):"n/a").arg(v[5]).arg(seq);dirty_=true;
    }
    return true;
  }
  void refreshDisplay(){
    dirty_=false;
    table_->setUpdatesEnabled(false);
    table_->setRowCount(events_.size());
    int row=0;
    for(auto it=events_.crbegin();it!=events_.crend();++it,++row){
      const auto &e=*it;
      table_->setItem(row,0,new QTableWidgetItem(QString::number(e.timestampUs)));
      auto *kind=new QTableWidgetItem(e.name);
      if(e.name=="GAP"||e.name=="TRACE_LOSS"||e.name=="DEADLINE_MISS"||e.name=="RELEASE_JITTER")kind->setForeground(QColor(180,35,35));
      table_->setItem(row,1,kind);
      QString actor=e.id<0?"-":taskName(e.id);
      if(e.name=="ISR_ENTER"||e.name=="ISR_EXIT"||e.name=="TIMER_ISR")actor=e.id==2?"TIM2 timer":"TIM7 timer";
      else if(e.name=="TRACE_LOSS")actor=QString("Dropped total: %1").arg(e.id);
      table_->setItem(row,2,new QTableWidgetItem(actor));table_->setItem(row,3,new QTableWidgetItem(e.source));
    }
    table_->setUpdatesEnabled(true);taskTimeline_->setEvents(events_);
    const qint64 now=displayClock_.nsecsElapsed();
    for(auto &event:events_)if(event.arrivalNs>=0){
      const quint64 dt=quint64(qMax<qint64>(0,now-event.arrivalNs));
      ++displaySamples_;displayDelaySumNs_+=dt;displayDelayMaxNs_=qMax(displayDelayMaxNs_,dt);
      event.arrivalNs=-1;
    }
    if(!qnxSummary_.isEmpty()&&!replaying_){QStringList lines{qnxSummary_};for(int id=1;id<=4;id++)if(!qnxTaskSummary_[id].isEmpty())lines<<qnxTaskSummary_[id];qnxLabel_->setText(lines.join("\n"));}
    updateStatus();
  }
  void receivePendingDatagrams()
  {
    int batch=0;
    while(socket_->hasPendingDatagrams()&&batch++<1000){
      const QNetworkDatagram datagram=socket_->receiveDatagram();
      if(replaying_)continue;
      if(consumeQnxMetrics(datagram.data()))continue;
      TraceEvent event{};
      if(!parseEvent(datagram.data(),&event)){++invalidCount_;dirty_=true;continue;}
      event.source=QStringLiteral("%1:%2").arg(datagram.senderAddress().toString()).arg(datagram.senderPort());
      if(liveAfterReplay_){events_.clear();resetMetrics();liveAfterReplay_=false;}
      if(!acceptEvent(event)){dirty_=true;continue;}
      event.arrivalNs=displayClock_.nsecsElapsed();
      appendEvent(event);++receivedCount_;
    }
    if(socket_->hasPendingDatagrams())QTimer::singleShot(0,this,[this]{receivePendingDatagrams();});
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
  QLabel *qnxLabel_=nullptr;
  QPushButton *recordButton_=nullptr,*replayButton_=nullptr;
  QFile recordFile_,replayFile_;
  bool dirty_=true,paused_=false,replaying_=false,pendingReplay_=false,firstReplay_=true,lastTimestampValid_=false,liveAfterReplay_=false;
  quint64 lastTimestamp_=0,qnxSequence_=0,replayFirstTs_=0,replayOffset_=0;
  QElapsedTimer replayClock_,displayClock_;
  quint64 displaySamples_=0,displayDelaySumNs_=0,displayDelayMaxNs_=0;
  TraceEvent replayEvent_{};
  QString qnxSummary_;
  QHash<int,QString> qnxTaskSummary_;
};

int main(int argc, char *argv[])
{
  QApplication application(argc, argv);
  TraceViewer viewer;
  viewer.show();
  return application.exec();
}
