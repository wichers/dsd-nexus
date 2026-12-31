/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DSDCONVERTER_H
#define DSDCONVERTER_H

#include <QObject>

#include "progressstats.h"

class QThread;
class DsdWorker;
struct DsdPipeParameters;

/**
 * @brief Runs one conversion at a time on a worker thread
 */
class DsdConverter : public QObject
{
    Q_OBJECT
public:
    enum Result { Succeeded, Failed, Cancelled };

    explicit DsdConverter(QObject *parent = nullptr);
    /** @brief Cancels a running conversion and waits for it */
    ~DsdConverter();

    /** @return false if a conversion is still running */
    bool start(const DsdPipeParameters &param);

    /** @brief Ask a running conversion to stop; finished() follows when it has */
    void cancel();
    bool isRunning() const;

signals:
    void outputDirChosen(const QString &path);
    void progressUpdated(const ConversionProgress &progress);
    /**
     * @param errorMessage Empty unless the conversion failed
     * @param damagedTracks Numbers of the tracks with silent spots
     */
    void finished(DsdConverter::Result result, const QString &errorMessage,
                  const QList<int> &damagedTracks);

private:
    void onWorkerFinished(int resultCode, const QString &errorMessage,
                          const QList<int> &damagedTracks);
    void endWorkerThread();

    QThread *m_thread;
    DsdWorker *m_worker;
};

#endif // DSDCONVERTER_H
