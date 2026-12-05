#pragma once

#include <QObject>
#include <QString>

class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void openImage() = 0;
    virtual void openMedia() = 0;
    virtual void chooseOutputDirectory(const QString &currentDir) = 0;

signals:
    void imageSelected(const QString &path);
    void mediaSelected(const QString &path);
    void directorySelected(const QString &path);
    void failed(const QString &message);
};
