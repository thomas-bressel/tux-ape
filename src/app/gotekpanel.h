#pragma once

#include <QWidget>

class QLabel;
class QToolButton;

// A Gotek's three seven-segment digits, as its front shows them.
class SevenSegments : public QWidget {
    Q_OBJECT

public:
    explicit SevenSegments(QWidget* parent = nullptr);
    // Digits, a dash, "d" and "A"; a space for a digit left dark.
    void setText(const QString& text);
    QString text() const { return text_; }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString text_ = QStringLiteral("---");
};

// A Gotek's front: its digits, its two buttons, and one to press both at
// once. What it shows is given; what is pressed is said by pressed(): 1
// the left button, 2 the right one, 3 both.
class GotekPanel : public QWidget {
    Q_OBJECT

public:
    explicit GotekPanel(QWidget* parent = nullptr);
    // The digits, and what is said of them to a screen reader and in the
    // tooltip: the drive, the image served.
    void setState(const QString& digits, const QString& description);
    QString digits() const;

signals:
    void pressed(int buttons);

private:
    SevenSegments* display_;
    QToolButton* left_;
    QToolButton* right_;
    QToolButton* both_;
};
