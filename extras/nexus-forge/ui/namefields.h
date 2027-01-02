/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * DSD-Nexus is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * DSD-Nexus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with DSD-Nexus; if not, see <https://www.gnu.org/licenses/>.
 */

#ifndef UI_NAMEFIELDS_H
#define UI_NAMEFIELDS_H

#include <QWidget>

#include "pipeline/dsdpipeparameters.h"

#include <libdsdpipe/dsdpipe.h>

class QAbstractButton;
class QFormLayout;
class QLineEdit;
class TextLine;

/** @brief Edits the masks for names, with an example of what each of them gives */
class NameFields : public QWidget
{
    Q_OBJECT

public:
    explicit NameFields(QWidget *parent = nullptr);

    /** @brief Show the masks of these parameters */
    void setMasks(const DsdPipeParameters &param);
    /** @brief Change only the masks; an empty field is the standard one */
    void getMasks(DsdPipeParameters *param) const;

    /** @brief Make the examples with the disc of this task, or with a made-up one if it has none */
    void setExample(const DsdPipeParameters &task);
    /** @param formats DsdOutputFormat flags, for the extension in the example */
    void setFormats(uint32_t formats);

    /** @brief The first mistake, or an empty string */
    QString problem() const;

    QFormLayout *form() const { return m_form; }

signals:
    void changed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct Field {
        dsdpipe_name_type_t type;
        QString name;
        QString standard;
        QString DsdPipeParameters::*mask;
        QLineEdit *edit;
        TextLine *example;

        QString text() const;
    };
    struct VariableButton { QAbstractButton *button; bool isTrackOnly; };

    QFormLayout *m_form;
    QList<Field> m_fields;
    QList<VariableButton> m_buttons;
    int m_active = 0;           /* Field that receives the variables */
    DiscInfo m_disc;
    AreaInfo m_area;
    TrackInfo m_track;
    QString m_trackExtension;

    void addField(dsdpipe_name_type_t type, const QString &name, const char *standard,
                  QString DsdPipeParameters::*mask);
    QLayout *createButtons();
    void setActive(int field);
    void insertVariable(const QString &name);
    QString exampleOf(const Field &field) const;
    QString problemOf(const Field &field) const;
    void refresh();
};

#endif // UI_NAMEFIELDS_H
