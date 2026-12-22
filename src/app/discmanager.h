#pragma once

#include <memory>
#include <span>

#include <QObject>
#include <QString>

#include "core/disc.h"

class Emulator;

// Looks after the discs in the emulated drives: which image file each one
// came from, loading and saving them, and the second disc each drive keeps
// ready for "Flip Disc".
class DiscManager : public QObject {
    Q_OBJECT

public:
    // Drives there may be: A: and B:, and C: and D: with WinAPE's "Enable
    // Four Drives".
    static constexpr int kDrives = 4;
    int drives() const { return fourDrives_ ? 4 : 2; }
    bool fourDrives() const { return fourDrives_; }
    // The discs in C: and D: are taken out when the two drives go.
    void setFourDrives(bool enabled);

    struct Info {
        bool present = false;
        bool modified = false;
        bool readOnly = false;  // the image file cannot be written
        QString path;
        QString description;
    };

    explicit DiscManager(Emulator* emulator, QObject* parent = nullptr);

    Info info(int drive) const;

    // Each of these returns an error message, or an empty string.
    // Whatever was in the drive is dropped: save it first if it matters.
    QString insert(int drive, const QString& path);
    // A disc image that is not a file of its own (it comes out of an
    // archive): `name` is what is shown for it. It cannot be written back,
    // and counts as a disc from a read-only file.
    QString insertImage(int drive, std::span<const uint8_t> image, const QString& name);
    QString createBlank(int drive, const QString& path, const tuxape::DiscFormat& format);
    // Writes the disc back to its image file if it has changed.
    QString save(int drive);

    void format(int drive, const tuxape::DiscFormat& format, bool clearUnused);
    void remove(int drive);
    // Exchanges the disc in the drive with the drive's spare.
    void flip(int drive);
    // Exchanges the discs in drives A and B.
    void swap();
    // True if the drive's spare disc has unsaved changes.
    bool spareModified(int drive) const;
    QString saveSpare(int drive);

    // "Allow Temporary Writes": discs from read-only files can be written
    // to in memory; the changes are thrown away.
    bool allowTemporaryWrites() const { return allowTemporaryWrites_; }
    void setAllowTemporaryWrites(bool allow);
    // "Prompt to Save Changes": ask before writing a changed disc back.
    bool promptToSave() const { return promptToSave_; }
    void setPromptToSave(bool prompt) { promptToSave_ = prompt; }
    // "Allow Single-sided read", per drive.
    bool singleSidedRead(int drive) const;
    void setSingleSidedRead(int drive, bool allow);

    // ---- A Gotek with HxC's firmware (core/gotek.h) in place of a drive ----

    // The drive it is in, or -1.
    int gotekDrive() const { return gotekDrive_; }
    // In place of `drive`, or out (-1, a 3" drive back): the disc that was
    // in that drive goes, save it first; a Gotek in another drive moves,
    // its key with it. Putting a disc file in its drive takes it out too.
    void setGotek(int drive);
    // Its USB key: a folder of the host's; empty takes the key out.
    // Returns an error message, or an empty string.
    QString setGotekKey(const QString& folder);
    QString gotekKey() const { return gotekKey_; }
    struct GotekState {
        int drive = -1;
        bool keyIn = false;
        QString digits;          // what its display shows
        QString image;           // the file it serves, empty for none
        int slot = 0, slotCount = 0;
        bool directAccess = false;
        bool operator==(const GotekState&) const = default;
    };
    GotekState gotekState() const;
    // Its buttons: 1 the left one, 2 the right one, 3 both.
    void pressGotek(int buttons);

    // What the drive lights show: the active drive (or -1) and where each
    // head is.
    struct Activity {
        int activeDrive = -1;
        int cylinder[kDrives] = {};
    };
    Activity activity() const;

signals:
    // The contents of a drive changed.
    void changed();
    // The Gotek has gone into a drive or out, or has another key.
    void gotekChanged();

private:
    struct Slot {
        std::unique_ptr<tuxape::Disc> disc;  // only used for the spare
        QString path;
        bool readOnly = false;
    };

    Emulator* emulator_;
    bool fourDrives_ = false;
    Slot current_[kDrives];  // the disc itself lives in the emulated drive
    Slot spare_[kDrives];
    bool allowTemporaryWrites_ = false;
    bool promptToSave_ = false;
    int gotekDrive_ = -1;
    QString gotekKey_;

    void place(int drive, std::unique_ptr<tuxape::Disc> disc, const QString& path, bool readOnly);
    static QString write(const tuxape::Disc& disc, const QString& path);
};
