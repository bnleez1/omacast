// Portal file chooser follows Omacut (MIT, David Heinemeier Hansson).
#include "portalfilepicker.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDir>
#include <QRandomGenerator>
#include <QUrl>

namespace {

struct PortalFilterRule {
    uint type;
    QString pattern;
};

using PortalFilterRules = QList<PortalFilterRule>;

struct PortalFileFilter {
    QString name;
    PortalFilterRules rules;
};

using PortalFileFilters = QList<PortalFileFilter>;

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilterRule &rule) {
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilterRule &rule) {
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFileFilter &filter) {
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFileFilter &filter) {
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

void registerPortalTypes() {
    static const bool registered = [] {
        qDBusRegisterMetaType<PortalFilterRule>();
        qDBusRegisterMetaType<PortalFilterRules>();
        qDBusRegisterMetaType<PortalFileFilter>();
        qDBusRegisterMetaType<PortalFileFilters>();
        return true;
    }();
    Q_UNUSED(registered);
}

QString portalToken() {
    return QStringLiteral("omacast_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate());
}

} // namespace

PortalFilePicker::PortalFilePicker(QObject *parent) : FilePicker(parent) {
    registerPortalTypes();
}

PortalFilePicker::~PortalFilePicker() {
    closePendingRequest();
    clearPending();
}

void PortalFilePicker::openImage() {
    const PortalFileFilters filters{
        {tr("Image files"), {{1, QStringLiteral("image/*")}, {0, QStringLiteral("*.png")}, {0, QStringLiteral("*.jpg")}, {0, QStringLiteral("*.jpeg")}, {0, QStringLiteral("*.webp")}, {0, QStringLiteral("*.svg")}}},
        {tr("All files"), {{0, QStringLiteral("*")}}},
    };
    QVariantMap options;
    options.insert(QStringLiteral("filters"), QVariant::fromValue(filters));
    requestFile(tr("Select image overlay"), options, Action::OpenImage);
}

void PortalFilePicker::openMedia() {
    const PortalFileFilters filters{
        {tr("Media files"), {{1, QStringLiteral("video/*")}, {1, QStringLiteral("audio/*")}, {0, QStringLiteral("*.mp4")}, {0, QStringLiteral("*.webm")}, {0, QStringLiteral("*.mkv")}, {0, QStringLiteral("*.mov")}, {0, QStringLiteral("*.mp3")}, {0, QStringLiteral("*.wav")}}},
        {tr("All files"), {{0, QStringLiteral("*")}}},
    };
    QVariantMap options;
    options.insert(QStringLiteral("filters"), QVariant::fromValue(filters));
    requestFile(tr("Select media clip"), options, Action::OpenMedia);
}

void PortalFilePicker::chooseOutputDirectory(const QString &currentDir) {
    QVariantMap options;
    options.insert(QStringLiteral("directory"), true);
    if (!currentDir.isEmpty() && QDir(currentDir).exists()) {
        QByteArray folder = currentDir.toUtf8();
        folder.append('\0');
        options.insert(QStringLiteral("current_folder"), folder);
    }
    requestFile(tr("Select recordings folder"), options, Action::ChooseDirectory);
}

bool PortalFilePicker::connectToRequestPath(const QString &path) {
    m_pendingPath = path;
    return QDBusConnection::sessionBus().connect(
        QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
        QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
        this, SLOT(handleResponse(uint,QVariantMap)));
}

void PortalFilePicker::closePendingRequest() {
    if (m_pendingPath.isEmpty())
        return;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
        QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Close"));
    QDBusConnection::sessionBus().send(msg);
}

void PortalFilePicker::requestFile(const QString &title, QVariantMap options, Action action) {
    closePendingRequest();
    clearPending();

    QDBusConnection bus = QDBusConnection::sessionBus();
    QDBusInterface portal(QStringLiteral("org.freedesktop.portal.Desktop"),
                          QStringLiteral("/org/freedesktop/portal/desktop"),
                          QStringLiteral("org.freedesktop.portal.FileChooser"),
                          bus);
    if (!portal.isValid()) {
        emit failed(tr("The desktop file chooser portal is not available."));
        return;
    }

    const QString token = portalToken();
    options.insert(QStringLiteral("handle_token"), token);
    QString sender = bus.baseService().mid(1);
    sender.replace(QLatin1Char('.'), QLatin1Char('_'));
    const QString predictedPath = QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);

    m_pendingAction = action;
    if (!connectToRequestPath(predictedPath)) {
        clearPending();
        emit failed(tr("Could not connect to the desktop file chooser response."));
        return;
    }

    const int generation = ++m_pendingGeneration;
    auto *watcher = new QDBusPendingCallWatcher(
        portal.asyncCall(QStringLiteral("OpenFile"), QString(), title, options), this);
    m_pendingWatcher = watcher;

    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, generation]() {
        QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        if (m_pendingWatcher == watcher)
            m_pendingWatcher = nullptr;

        if (generation != m_pendingGeneration || m_pendingAction == Action::None)
            return;

        if (reply.isError()) {
            clearPending();
            emit failed(tr("The desktop file chooser failed: %1").arg(reply.error().message()));
            return;
        }

        const QString actualPath = reply.value().path();
        if (actualPath != m_pendingPath) {
            QDBusConnection::sessionBus().disconnect(
                QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
                QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
                this, SLOT(handleResponse(uint,QVariantMap)));
            if (!connectToRequestPath(actualPath)) {
                clearPending();
                emit failed(tr("Could not connect to the desktop file chooser response."));
            }
        }
    });
}

void PortalFilePicker::handleResponse(uint response, const QVariantMap &results) {
    const Action action = m_pendingAction;
    clearPending();

    if (response != 0)
        return;

    const QStringList uris = results.value(QStringLiteral("uris")).toStringList();
    if (uris.isEmpty())
        return;

    const QString localPath = QUrl(uris.first()).toLocalFile();
    if (localPath.isEmpty())
        return;

    switch (action) {
    case Action::OpenImage:
        emit imageSelected(localPath);
        break;
    case Action::OpenMedia:
        emit mediaSelected(localPath);
        break;
    case Action::ChooseDirectory:
        emit directorySelected(localPath);
        break;
    case Action::None:
        break;
    }
}

void PortalFilePicker::clearPending() {
    if (m_pendingWatcher) {
        m_pendingWatcher->deleteLater();
        m_pendingWatcher = nullptr;
    }
    if (!m_pendingPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            QStringLiteral("org.freedesktop.portal.Desktop"), m_pendingPath,
            QStringLiteral("org.freedesktop.portal.Request"), QStringLiteral("Response"),
            this, SLOT(handleResponse(uint,QVariantMap)));
    }
    m_pendingPath.clear();
    m_pendingAction = Action::None;
}
