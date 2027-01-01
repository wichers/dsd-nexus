/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "fixtures.h"
#include "pipeline/extractworker.h"
#include "services/constants.h"
#include "ui/extractdialog.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

#include <functional>
#include <utility>

using namespace Fixtures;

class TestExtractDialog : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_dir.reset(new QTemporaryDir);
        useSettings(*m_dir);
        QDir(m_dir->path()).mkdir("copies");
        QSettings().setValue("extract/last_output_dir", m_dir->filePath("copies"));
        m_source = writeDisc(*m_dir, "disc.iso");
    }
    void suggestsName();
    void copies();
    void copiesWithoutConnecting();
    void offersCopyToQueue_data();
    void offersCopyToQueue();
    void cancels();
    void cancelsTooLate();
    void reportsFailure();
    void asksBeforeReplacing();
    void remembersSources();

private:
    QScopedPointer<QTemporaryDir> m_dir;
    QString m_source;

    static void setSource(ExtractDialog &dialog, const QString &source)
    {
        dialog.findChild<QComboBox *>("source")->setEditText(source);
    }
    static QString output(const ExtractDialog &dialog)
    {
        return QDir::fromNativeSeparators(dialog.findChild<QLineEdit *>("output")->text());
    }
    static void setOutput(ExtractDialog &dialog, const QString &path)
    {
        dialog.findChild<QLineEdit *>("output")->setText(path);
    }
    static QPushButton *button(const ExtractDialog &dialog, const char *name)
    {
        return dialog.findChild<QPushButton *>(name);
    }
    static bool isIdle(const ExtractDialog &dialog)
    {
        return button(dialog, "start")->isEnabled();
    }
    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    QStringList copiesDir() const
    {
        return QDir(m_dir->filePath("copies")).entryList(QDir::Files | QDir::Hidden);
    }
};

void TestExtractDialog::suggestsName()
{
    ExtractDialog dialog;
    QVERIFY(!isIdle(dialog)); /* nothing to start without a source */
    setSource(dialog, m_source);
    button(dialog, "connect")->click();
    QTRY_VERIFY(isIdle(dialog));
    QVERIFY(output(dialog).startsWith(m_dir->filePath("copies") + '/'));
    QVERIFY(output(dialog).contains("Test album"));
    QVERIFY(output(dialog).endsWith(".iso"));
    QVERIFY(copiesDir().isEmpty());

    /* Another source has another name, but a name of the user stays */
    setSource(dialog, m_dir->filePath("other.iso"));
    QVERIFY(output(dialog).isEmpty());
    setOutput(dialog, m_dir->filePath("mine.iso"));
    setSource(dialog, m_source);
    button(dialog, "connect")->click();
    QTRY_VERIFY(isIdle(dialog));
    QCOMPARE(output(dialog), m_dir->filePath("mine.iso"));
}

void TestExtractDialog::copies()
{
    ExtractDialog dialog;
    dialog.show();
    QSignalSpy finished(&dialog, &ExtractDialog::copyFinished);
    QSignalSpy added(&dialog, &ExtractDialog::addToQueueRequested);
    const QString copy = m_dir->filePath("copies/copy.iso");
    setSource(dialog, m_source);
    setOutput(dialog, copy);
    QVERIFY(!button(dialog, "addToQueue")->isVisible());
    button(dialog, "start")->click();
    QVERIFY(dialog.isCopying());
    QVERIFY(!isIdle(dialog));
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toBool(), true);
    QVERIFY(!dialog.isCopying());
    QVERIFY(contents(copy) == contents(m_source));

    button(dialog, "addToQueue")->click();
    QCOMPARE(added.count(), 1);
    QCOMPARE(added.first().at(0).toString(), copy);
}

void TestExtractDialog::copiesWithoutConnecting()
{
    ExtractDialog dialog;
    QSignalSpy finished(&dialog, &ExtractDialog::copyFinished);
    setSource(dialog, m_source);
    button(dialog, "start")->click();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(copiesDir().size(), 1);
    QVERIFY(contents(output(dialog)) == contents(m_source));
}

/** Calls a function when a widget is shown, which is during the copy for "Add to Queue..." */
class ShowWatcher : public QObject
{
public:
    ShowWatcher(QWidget *widget, std::function<void()> action)
        : m_action(std::move(action))
    {
        widget->installEventFilter(this);
    }
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Show && m_action)
            std::exchange(m_action, nullptr)();
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void()> m_action;
};

void TestExtractDialog::offersCopyToQueue_data()
{
    QTest::addColumn<bool>("cancel");
    QTest::newRow("complete") << false;
    QTest::newRow("cancelled") << true;
}

void TestExtractDialog::offersCopyToQueue()
{
    QFETCH(bool, cancel);
    ExtractDialog dialog;
    dialog.show();
    QSignalSpy finished(&dialog, &ExtractDialog::copyFinished);
    std::shared_ptr<DiscCopy> added;
    connect(&dialog, &ExtractDialog::addCopyToQueueRequested, &dialog,
            [&](const QString &path, const DiscInfo &disc, const std::shared_ptr<DiscCopy> &copy) {
                QCOMPARE(path, output(dialog));
                QCOMPARE(disc.title, QString("Test album"));
                added = copy;
            });
    bool wasCopying = false;
    ShowWatcher watcher(button(dialog, "addToQueue"), [&]() {
        wasCopying = dialog.isCopying();
        button(dialog, "addToQueue")->click();
        if (cancel)
            button(dialog, "cancel")->click();
    });
    setSource(dialog, m_source);
    button(dialog, "start")->click();
    QTRY_VERIFY(added && isIdle(dialog));
    QVERIFY(wasCopying);

    /* A copy can be complete before it is cancelled */
    const bool complete = finished.count() == 1;
    QVERIFY(complete || cancel);
    QCOMPARE(added->wait(0), complete ? SACD_COPY_COMPLETE : SACD_COPY_CANCELLED);
    QCOMPARE(added->failure().isEmpty(), complete);
    QVERIFY(!added->isRunning());
}

void TestExtractDialog::cancels()
{
    ExtractDialog dialog;
    QSignalSpy finished(&dialog, &ExtractDialog::copyFinished);
    setSource(dialog, m_source);
    for (const QString &name : {m_dir->filePath("copies/copy.iso"), QString()}) {
        setOutput(dialog, name);
        button(dialog, "start")->click();
        button(dialog, "cancel")->click();
        QTRY_VERIFY(isIdle(dialog));
        QVERIFY(copiesDir().isEmpty());
        QVERIFY(!button(dialog, "addToQueue")->isVisibleTo(&dialog));
    }
    QCOMPARE(finished.count(), 0);

    /* Closing the program during a copy */
    setOutput(dialog, m_dir->filePath("copies/copy.iso"));
    button(dialog, "start")->click();
}

void TestExtractDialog::cancelsTooLate()
{
    const QString copy = m_dir->filePath("copies/copy.iso");
    ExtractWorker worker;
    bool wasComplete = false;
    QList<ExtractWorker::Result> results;
    connect(&worker, &ExtractWorker::progressUpdated, this, [&](quint64 bytesDone, quint64 bytesTotal) {
        if (bytesDone == bytesTotal) {
            wasComplete = true;
            worker.cancel();
        }
    });
    connect(&worker, &ExtractWorker::finished, this,
            [&](ExtractWorker::Result result) { results << result; });
    worker.run(m_source, copy);
    QVERIFY(wasComplete);
    QCOMPARE(results, QList<ExtractWorker::Result>{ExtractWorker::Succeeded});
    QVERIFY(contents(copy) == contents(m_source));
}

void TestExtractDialog::reportsFailure()
{
    ExtractDialog dialog;
    QSignalSpy finished(&dialog, &ExtractDialog::copyFinished);
    setSource(dialog, writeGarbage(*m_dir, "bad.iso"));
    setOutput(dialog, m_dir->filePath("copies/copy.iso"));
    button(dialog, "start")->click();
    QTRY_COMPARE(finished.count(), 1);
    QCOMPARE(finished.first().at(0).toBool(), false);
    QVERIFY(!dialog.findChild<QLabel *>("status")->text().isEmpty());
    QVERIFY(copiesDir().isEmpty());
    QVERIFY(QSettings().value("extract/recent_sources").toStringList().isEmpty());
}

void TestExtractDialog::asksBeforeReplacing()
{
    const QString copy = writeGarbage(*m_dir, "copies/copy.iso");
    const QByteArray before = contents(copy);
    ExtractDialog dialog;
    dialog.show();
    QSignalSpy finished(&dialog, &ExtractDialog::copyFinished);
    setSource(dialog, m_source);
    setOutput(dialog, copy);

    const auto answer = [](QMessageBox::StandardButton choice) {
        QTimer::singleShot(0, qApp, [choice]() {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->button(choice)->click();
        });
    };
    answer(QMessageBox::No);
    button(dialog, "start")->click();
    QVERIFY(isIdle(dialog));
    QVERIFY(contents(copy) == before);

    answer(QMessageBox::Yes);
    button(dialog, "start")->click();
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(contents(copy) == contents(m_source));
}

void TestExtractDialog::remembersSources()
{
    const int limit = Constants::getInteger("NumRecentPaths");
    QString last;
    for (int i = 0; i < limit + 2; ++i) {
        ExtractDialog dialog;
        last = writeDisc(*m_dir, QString("disc%1.iso").arg(i));
        setSource(dialog, last);
        button(dialog, "connect")->click();
        QTRY_VERIFY(isIdle(dialog));
    }
    ExtractDialog dialog;
    auto *sources = dialog.findChild<QComboBox *>("source");
    QCOMPARE(sources->count(), limit);
    QCOMPARE(sources->currentText(), last);
}

QTEST_MAIN(TestExtractDialog)
#include "test_extractdialog.moc"
