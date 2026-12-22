#include "discmanager.h"

#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include "emulator.h"

using tuxape::Cpc;
using tuxape::Disc;

DiscManager::DiscManager(Emulator* emulator, QObject* parent)
    : QObject(parent)
    , emulator_(emulator)
{
}

DiscManager::Info DiscManager::info(int drive) const
{
    Info info;
    info.path = current_[drive].path;
    info.readOnly = current_[drive].readOnly;
    emulator_->withMachine([&](Cpc& cpc) {
        // A Gotek's: the image it serves from its key.
        if (drive == gotekDrive_ && cpc.gotek()) {
            info.path = QString::fromStdString(cpc.gotek()->servedPath().string());
            info.readOnly = false;
        }
        if (const Disc* disc = cpc.fdc().drive(drive).disc.get()) {
            info.present = true;
            info.modified = disc->modified;
            info.description = QString::fromStdString(disc->describe());
        }
    });
    return info;
}

void DiscManager::place(int drive, std::unique_ptr<Disc> disc, const QString& path, bool readOnly)
{
    // A disc file in a Gotek's drive: a 3" drive is back.
    if (drive == gotekDrive_)
        setGotek(-1);
    if (disc)
        disc->writeProtected = readOnly && !allowTemporaryWrites_;
    current_[drive].path = path;
    current_[drive].readOnly = readOnly;
    emulator_->withMachine([&](Cpc& cpc) { cpc.fdc().drive(drive).disc = std::move(disc); });
    emit changed();
}

QString DiscManager::insert(int drive, const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return tr("Cannot open %1: %2").arg(path, file.errorString());
    const QByteArray bytes = file.readAll();
    auto disc = Disc::fromImage({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())});
    if (!disc)
        return tr("%1 is not a disc image TuxAPE can read.").arg(QFileInfo(path).fileName());
    place(drive, std::make_unique<Disc>(std::move(*disc)), path, !QFileInfo(path).isWritable());
    return {};
}

QString DiscManager::insertImage(int drive, std::span<const uint8_t> image, const QString& name)
{
    auto disc = Disc::fromImage(image);
    if (!disc)
        return tr("%1 is not a disc image TuxAPE can read.").arg(name);
    place(drive, std::make_unique<Disc>(std::move(*disc)), name, true);
    return {};
}

QString DiscManager::createBlank(int drive, const QString& path, const tuxape::DiscFormat& format)
{
    auto disc = std::make_unique<Disc>();
    disc->format(format);
    disc->modified = false;
    if (const QString error = write(*disc, path); !error.isEmpty())
        return error;
    place(drive, std::move(disc), path, false);
    return {};
}

QString DiscManager::write(const Disc& disc, const QString& path)
{
    // An HFE file stays one, written over what it holds: only the tracks
    // that changed, the rest to the bit as it was.
    QByteArray before;
    if (QFile old(path); old.open(QIODevice::ReadOnly) && old.peek(8) == "HXCPICFE")
        before = old.readAll();
    const bool hfe = !before.isEmpty() || path.endsWith(QLatin1String(".hfe"), Qt::CaseInsensitive);
    const std::vector<uint8_t> bytes
        = hfe ? disc.toHfe({reinterpret_cast<const uint8_t*>(before.constData()), static_cast<size_t>(before.size())})
              : disc.toDsk();
    // Written to a temporary file and renamed, so a failure part-way
    // cannot destroy the existing image.
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size())) < 0
        || !file.commit())
        return tr("Cannot write %1: %2").arg(path, file.errorString());
    return {};
}

QString DiscManager::save(int drive)
{
    if (drive == gotekDrive_) {
        const bool ok = emulator_->withMachine([](Cpc& cpc) { return !cpc.gotek() || cpc.gotek()->flush(); });
        return ok ? QString() : tr("Cannot write the image back to the Gotek's key.");
    }
    // Changes to a disc from a read-only file are temporary by definition.
    if (current_[drive].readOnly || current_[drive].path.isEmpty())
        return {};
    return emulator_->withMachine([&](Cpc& cpc) -> QString {
        Disc* disc = cpc.fdc().drive(drive).disc.get();
        if (!disc || !disc->modified)
            return {};
        const QString error = write(*disc, current_[drive].path);
        if (error.isEmpty())
            disc->modified = false;
        return error;
    });
}

void DiscManager::format(int drive, const tuxape::DiscFormat& format, bool clearUnused)
{
    emulator_->withMachine([&](Cpc& cpc) {
        if (Disc* disc = cpc.fdc().drive(drive).disc.get())
            disc->format(format, clearUnused);
    });
    emit changed();
}

void DiscManager::remove(int drive)
{
    place(drive, nullptr, {}, false);
}

void DiscManager::flip(int drive)
{
    // A Gotek has no other side to turn to: its buttons choose.
    if (drive == gotekDrive_)
        return;
    emulator_->withMachine([&](Cpc& cpc) { std::swap(cpc.fdc().drive(drive).disc, spare_[drive].disc); });
    std::swap(current_[drive].path, spare_[drive].path);
    std::swap(current_[drive].readOnly, spare_[drive].readOnly);
    emit changed();
}

void DiscManager::setFourDrives(bool enabled)
{
    if (enabled == fourDrives_)
        return;
    fourDrives_ = enabled;
    if (!enabled) {
        if (gotekDrive_ >= 2)
            setGotek(-1);
        remove(2);
        remove(3);
    }
    emulator_->withMachine([enabled](Cpc& cpc) { cpc.fdc().setFourDrives(enabled); });
    emit changed();
}

void DiscManager::swap()
{
    if (gotekDrive_ == 0 || gotekDrive_ == 1)
        return;
    emulator_->withMachine([](Cpc& cpc) { std::swap(cpc.fdc().drive(0).disc, cpc.fdc().drive(1).disc); });
    std::swap(current_[0].path, current_[1].path);
    std::swap(current_[0].readOnly, current_[1].readOnly);
    emit changed();
}

bool DiscManager::spareModified(int drive) const
{
    return spare_[drive].disc && spare_[drive].disc->modified && !spare_[drive].readOnly;
}

QString DiscManager::saveSpare(int drive)
{
    if (!spareModified(drive) || spare_[drive].readOnly || spare_[drive].path.isEmpty())
        return {};
    const QString error = write(*spare_[drive].disc, spare_[drive].path);
    if (error.isEmpty())
        spare_[drive].disc->modified = false;
    return error;
}

void DiscManager::setAllowTemporaryWrites(bool allow)
{
    allowTemporaryWrites_ = allow;
    emulator_->withMachine([&](Cpc& cpc) {
        for (int drive = 0; drive < kDrives; ++drive)
            if (Disc* disc = cpc.fdc().drive(drive).disc.get())
                disc->writeProtected = current_[drive].readOnly && !allow;
    });
    for (int drive = 0; drive < kDrives; ++drive)
        if (spare_[drive].disc)
            spare_[drive].disc->writeProtected = spare_[drive].readOnly && !allow;
}

bool DiscManager::singleSidedRead(int drive) const
{
    return emulator_->withMachine([&](Cpc& cpc) { return cpc.fdc().drive(drive).singleSidedRead; });
}

void DiscManager::setSingleSidedRead(int drive, bool allow)
{
    emulator_->withMachine([&](Cpc& cpc) { cpc.fdc().drive(drive).singleSidedRead = allow; });
}

DiscManager::Activity DiscManager::activity() const
{
    return emulator_->withMachine([](Cpc& cpc) {
        Activity activity;
        activity.activeDrive = cpc.fdc().activeDrive();
        for (int drive = 0; drive < kDrives; ++drive)
            activity.cylinder[drive] = cpc.fdc().drive(drive).cylinder;
        return activity;
    });
}

void DiscManager::setGotek(int drive)
{
    if (drive == gotekDrive_)
        return;
    gotekDrive_ = drive;
    if (drive >= 0) {
        current_[drive].path.clear();
        current_[drive].readOnly = false;
    }
    const std::string key = gotekKey_.toStdString();
    emulator_->withMachine([&](Cpc& cpc) {
        cpc.fitGotek(drive);
        if (cpc.gotek() && !key.empty())
            cpc.gotek()->insertKey(key);
    });
    emit gotekChanged();
    emit changed();
}

QString DiscManager::setGotekKey(const QString& folder)
{
    std::string error;
    const bool ok = emulator_->withMachine([&](Cpc& cpc) {
        if (!cpc.gotek())
            return true;
        if (folder.isEmpty()) {
            cpc.gotek()->removeKey();
            return true;
        }
        return cpc.gotek()->insertKey(folder.toStdString(), &error);
    });
    if (!ok)
        return tr("The Gotek cannot use %1 as its USB key: %2").arg(folder, QString::fromStdString(error));
    gotekKey_ = folder;
    emit gotekChanged();
    emit changed();
    return {};
}

DiscManager::GotekState DiscManager::gotekState() const
{
    return emulator_->withMachine([](Cpc& cpc) {
        GotekState state;
        if (const tuxape::Gotek* gotek = cpc.gotek()) {
            state.drive = gotek->drive();
            state.keyIn = gotek->keyPresent();
            state.digits = QString::fromStdString(gotek->display());
            state.image = QString::fromStdString(gotek->imageName());
            state.slot = gotek->slot();
            state.slotCount = gotek->slotCount();
            state.directAccess = gotek->directAccess();
        }
        return state;
    });
}

void DiscManager::pressGotek(int buttons)
{
    emulator_->withMachine([buttons](Cpc& cpc) {
        tuxape::Gotek* gotek = cpc.gotek();
        if (!gotek)
            return;
        if (buttons == 3)
            gotek->pressBoth();
        else if (buttons == 1)
            gotek->pressLeft();
        else if (buttons == 2)
            gotek->pressRight();
    });
    emit changed();
}
