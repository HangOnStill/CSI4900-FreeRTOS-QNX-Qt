#include <QApplication>
#include <QByteArray>
#include <QHeaderView>
#include <QHostAddress>
#include <QLabel>
#include <QMainWindow>
#include <QNetworkDatagram>
#include <QStatusBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QUdpSocket>
#include <QVBoxLayout>
#include <QWidget>

namespace
{
constexpr quint16 UdpPort = 5005;
constexpr int MaximumRows = 500;

QString taskName(int id)
{
  switch (id)
  {
    case 1:
      return QStringLiteral("SensorTask (1)");
    case 2:
      return QStringLiteral("ControlTask (2)");
    case 3:
      return QStringLiteral("LoggerTask (3)");
    case 4:
      return QStringLiteral("CommunicationTask (4)");
    default:
      return QStringLiteral("Task %1").arg(id);
  }
}
}

class TraceViewer final : public QMainWindow
{
public:
  TraceViewer()
    : socket_(new QUdpSocket(this)),
      table_(new QTableWidget(this))
  {
    setWindowTitle(QStringLiteral("CSI4900 UDP Trace Viewer"));
    resize(760, 420);

    auto *description = new QLabel(
        QStringLiteral("Live task-switch events received on UDP port %1.")
            .arg(UdpPort),
        this);

    table_->setColumnCount(4);
    table_->setHorizontalHeaderLabels(
        {QStringLiteral("Timestamp (us)"), QStringLiteral("Event"),
         QStringLiteral("Task"), QStringLiteral("Source")});
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);

    auto *layout = new QVBoxLayout;
    layout->addWidget(description);
    layout->addWidget(table_);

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

  bool parseEvent(const QByteArray &datagram, QString *timestamp,
                  QString *eventName, int *taskId) const
  {
    const QList<QByteArray> fields = datagram.trimmed().split(',');
    if (fields.size() != 3)
      return false;

    bool timestampValid = false;
    const qulonglong parsedTimestamp = fields[0].toULongLong(&timestampValid);
    if (!timestampValid)
      return false;

    const QByteArray parsedEvent = fields[1];
    bool taskIdValid = false;
    const int parsedTaskId = fields[2].toInt(&taskIdValid);
    if (!taskIdValid)
      return false;

    if (parsedEvent == "SWITCH_IN" || parsedEvent == "SWITCH_OUT")
    {
      if (parsedTaskId < 1)
        return false;
    }
    else if (parsedEvent == "GAP")
    {
      if (parsedTaskId != -1)
        return false;
    }
    else
    {
      return false;
    }

    *timestamp = QString::number(parsedTimestamp);
    *eventName = QString::fromLatin1(parsedEvent);
    *taskId = parsedTaskId;
    return true;
  }

  void receivePendingDatagrams()
  {
    while (socket_->hasPendingDatagrams())
    {
      const QNetworkDatagram datagram = socket_->receiveDatagram();
      QString timestamp;
      QString eventName;
      int taskId = -1;
      if (!parseEvent(datagram.data(), &timestamp, &eventName, &taskId))
      {
        ++invalidCount_;
        updateStatus();
        continue;
      }

      table_->insertRow(0);
      table_->setItem(0, 0, new QTableWidgetItem(timestamp));
      table_->setItem(0, 1, new QTableWidgetItem(eventName));
      table_->setItem(
          0, 2, new QTableWidgetItem(taskId == -1 ? QStringLiteral("-")
                                                  : taskName(taskId)));
      table_->setItem(
          0, 3,
          new QTableWidgetItem(
              QStringLiteral("%1:%2")
                  .arg(datagram.senderAddress().toString())
                  .arg(datagram.senderPort())));

      while (table_->rowCount() > MaximumRows)
        table_->removeRow(table_->rowCount() - 1);

      ++receivedCount_;
      updateStatus();
    }
  }

  QUdpSocket *socket_;
  QTableWidget *table_;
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
