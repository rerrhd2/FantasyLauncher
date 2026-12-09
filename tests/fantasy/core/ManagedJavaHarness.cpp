// Isolated integration harness. Links the existing Release Launcher_logic.lib.
// No production classes are replaced or mocked.
#include "Application.h"
#include "InstanceList.h"
#include "java/JavaChecker.h"
#include "java/download/ArchiveDownloadTask.h"
#include "minecraft/auth/AccountList.h"
#include "net/HttpMetaCache.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QWizard>
#include <iostream>

static bool wizardDismissed = false;
static bool rejectNegativeRetryDialogs = false;
static QJsonArray rejectedRetryDialogs;
static QString reportPath;
static QJsonObject report;

static QString utc() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }
static QByteArray sha256File(const QString& path);
static void saveReport()
{
    QFile output(reportPath);
    if (output.open(QIODevice::WriteOnly))
        output.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
}

class DisposableWizardFilter : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::Show && QByteArray(object->metaObject()->className()) == "SetupWizard") {
            auto* dialog = qobject_cast<QDialog*>(object);
            if (dialog) {
                QTimer::singleShot(0, dialog, [dialog] {
                    wizardDismissed = true;
                    dialog->reject();
                });
            }
        }
        if (rejectNegativeRetryDialogs && event->type() == QEvent::Show &&
            QByteArray(object->metaObject()->className()) == "NetworkJobFailedDialog") {
            auto* dialog = qobject_cast<QDialog*>(object);
            if (dialog) {
                rejectedRetryDialogs.append(QJsonObject{{"class", "NetworkJobFailedDialog"}, {"at_utc", utc()},
                                                        {"action", "Reject normal retry prompt in negative test"}});
                QTimer::singleShot(0, dialog, &QDialog::reject);
            }
        }
        return false;
    }
};

static void installDisposableWizardFilter()
{
    auto* filter = new DisposableWizardFilter(QCoreApplication::instance());
    QCoreApplication::instance()->installEventFilter(filter);
}
Q_COREAPP_STARTUP_FUNCTION(installDisposableWizardFilter)

static QJsonObject runDownload(const QUrl& url, const QString& destination, const QString& hash, int timeoutMs = 360000)
{
    const auto started = utc();
    Java::ArchiveDownloadTask task(url, destination, "sha256", hash);
    QEventLoop loop;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QElapsedTimer elapsed;
    elapsed.start();
    bool timedOut = false;
    QJsonArray statuses, progress, steps, replies;
    int finishedCount = 0;
    int progressCount = 0, stepCount = 0;
    qint64 lastProgressTime = -1000, lastStepTime = -1000;
    QObject::connect(&task, &Task::status, &loop, [&](const QString& text) {
        statuses.append(QJsonObject{{"at_ms", elapsed.elapsed()}, {"text", text}});
    });
    QObject::connect(&task, &Task::progress, &loop, [&](qint64 current, qint64 total) {
        ++progressCount;
        if (elapsed.elapsed() - lastProgressTime >= 200 || current == total || progress.size() < 4) {
            progress.append(QJsonObject{{"at_ms", elapsed.elapsed()}, {"current", current}, {"total", total}});
            lastProgressTime = elapsed.elapsed();
        }
    });
    QObject::connect(&task, &Task::stepProgress, &loop, [&](const TaskStepProgress& step) {
        ++stepCount;
        if (elapsed.elapsed() - lastStepTime >= 200 || step.isDone() || steps.size() < 4) {
            steps.append(QJsonObject{{"at_ms", elapsed.elapsed()}, {"current", step.current}, {"total", step.total},
                                     {"state", int(step.state)}, {"status", step.status}});
            lastStepTime = elapsed.elapsed();
        }
    });
    QObject::connect(APPLICATION->network(), &QNetworkAccessManager::finished, &loop, [&](QNetworkReply* reply) {
        replies.append(QJsonObject{{"url_without_query", reply->url().adjusted(QUrl::RemoveQuery).toString()},
                                   {"http_status", reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()},
                                   {"network_error", int(reply->error())},
                                   {"from_cache", reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool()}});
    });
    QObject::connect(&task, &Task::finished, &loop, [&] { ++finishedCount; loop.quit(); });
    QObject::connect(&watchdog, &QTimer::timeout, &loop, [&] { timedOut = true; task.abort(); loop.quit(); });
    watchdog.start(timeoutMs);
    task.start();
    if (!task.isFinished())
        loop.exec();
    watchdog.stop();
    return QJsonObject{{"url", url.toString()}, {"destination", destination}, {"started_utc", started},
                       {"success", task.wasSuccessful()}, {"state", int(task.getState())},
                        {"timed_out", timedOut}, {"failure_reason", task.failReason()},
                        {"task_finished", task.isFinished()}, {"task_running", task.isRunning()},
                        {"finished_signal_count", finishedCount}, {"network_replies", replies},
                       {"elapsed_ms", elapsed.elapsed()}, {"statuses", statuses},
                       {"progress_signal_count", progressCount}, {"progress_samples", progress},
                       {"step_progress_signal_count", stepCount}, {"step_progress_samples", steps}};
}

static QJsonObject runChecker(const QString& path, int expectedMajor, const QString& expectedVendor, int timeoutMs = 30000)
{
    JavaChecker checker(path, "");
    QEventLoop loop;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    bool timedOut = false, validResult = false;
    int resultCount = 0, finishedCount = 0;
    QElapsedTimer elapsed;
    elapsed.start();
    QJsonObject value{{"path", path}, {"expected_major", expectedMajor}, {"expected_vendor", expectedVendor}};
    QObject::connect(&checker, &JavaChecker::checkFinished, &loop, [&](const JavaChecker::Result& result) {
        ++resultCount;
        bool valid = result.validity == JavaChecker::Result::Validity::Valid;
        value.insert("result_path", result.path);
        value.insert("validity", int(result.validity));
        value.insert("is_64bit", result.is_64bit);
        value.insert("real_platform", result.realPlatform);
        value.insert("major", result.javaVersion.major());
        value.insert("version", result.javaVersion.toString());
        value.insert("vendor", result.javaVendor);
        value.insert("stdout", result.outLog);
        value.insert("stderr", result.errorLog);
        validResult = valid && result.is_64bit && result.realPlatform == "amd64" && result.path == path &&
                      result.javaVersion.major() == expectedMajor && result.javaVendor == expectedVendor;
    });
    // Result alone is not completion: a regression that omits emitSucceeded must fail.
    QObject::connect(&checker, &Task::finished, &loop, [&] { ++finishedCount; loop.quit(); });
    QObject::connect(&watchdog, &QTimer::timeout, &loop, [&] { timedOut = true; loop.quit(); });
    watchdog.start(timeoutMs);
    checker.start();
    if (!checker.isFinished())
        loop.exec();
    watchdog.stop();
    value.insert("result_emitted", resultCount != 0);
    value.insert("result_signal_count", resultCount);
    value.insert("finished_signal_count", finishedCount);
    value.insert("elapsed_ms", elapsed.elapsed());
    value.insert("timed_out", timedOut);
    value.insert("task_finished", checker.isFinished());
    value.insert("task_running", checker.isRunning());
    value.insert("task_success", checker.wasSuccessful());
    value.insert("task_state", int(checker.getState()));
    bool completed = !timedOut && resultCount == 1 && finishedCount == 1 && checker.isFinished() &&
                     !checker.isRunning() && checker.wasSuccessful();
    value.insert("completion_passed", completed);
    value.insert("passed", validResult && completed);
    return value;
}

static bool checkerErrorPassed(const QJsonObject& outcome)
{
    return outcome.value("completion_passed").toBool() && outcome.value("task_finished").toBool() &&
           !outcome.value("passed").toBool() && !outcome.value("timed_out").toBool() &&
           outcome.value("validity").toInt(-1) == int(JavaChecker::Result::Validity::Errored) &&
           outcome.value("result_path").toString() == outcome.value("path").toString() &&
           !outcome.value("stderr").toString().isEmpty();
}

static bool downloadFailurePassed(const QJsonObject& outcome)
{
    return !outcome.value("success").toBool() && !outcome.value("timed_out").toBool() &&
           outcome.value("task_finished").toBool() && !outcome.value("task_running").toBool() &&
           outcome.value("finished_signal_count").toInt() == 1 &&
           outcome.value("state").toInt(-1) == int(Task::State::Failed) &&
           !outcome.value("failure_reason").toString().isEmpty();
}

static QByteArray sha256File(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return {};
    return hash.result().toHex();
}

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    Q_INIT_RESOURCE(multimc);
    Q_INIT_RESOURCE(backgrounds);
    Q_INIT_RESOURCE(fantasy);
    Q_INIT_RESOURCE(documents);
    Q_INIT_RESOURCE(prismlauncher);
    Q_INIT_RESOURCE(pe_dark);
    Q_INIT_RESOURCE(pe_light);
    Q_INIT_RESOURCE(pe_blue);
    Q_INIT_RESOURCE(pe_colored);
    Q_INIT_RESOURCE(breeze_dark);
    Q_INIT_RESOURCE(breeze_light);
    Q_INIT_RESOURCE(flat);
    Q_INIT_RESOURCE(flat_white);
    Q_INIT_RESOURCE(shaders);

    reportPath = qEnvironmentVariable("FANTASY_MANAGED_JAVA_REPORT");
    const auto expectedRoot = QDir::fromNativeSeparators(qEnvironmentVariable("FANTASY_MANAGED_JAVA_DATA_ROOT"));
    const auto expectedJar = QFileInfo(qEnvironmentVariable("FANTASY_MANAGED_JAVA_CHECKER_JAR")).canonicalFilePath();
    // Refuse arbitrary launcher arguments, existing profiles and any non-disposable data directory.
    if (reportPath.isEmpty() || qEnvironmentVariable("FANTASY_MANAGED_JAVA_MANIFEST").isEmpty() ||
        expectedRoot.isEmpty() || expectedJar.isEmpty() || argc != 3 || QByteArray(argv[1]) != "--dir" ||
        QDir::cleanPath(QDir::fromNativeSeparators(QString::fromLocal8Bit(argv[2]))) != QDir::cleanPath(expectedRoot) ||
        !QDir(expectedRoot).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty())
        return 64;
    report = {{"schema_version", 2}, {"started_utc", utc()},
               {"scope", "Real Application, network, metacache, Java::ArchiveDownloadTask and JavaChecker integration; not a Minecraft launch."},
               {"data_root_empty_before", true}, {"minecraft_launch_requested", false},
               {"production_sources_modified", false}, {"global_cmake_modified", false}};
    saveReport();

    Application app(argc, argv);
    report.insert("application_status", int(app.status()));
    report.insert("data_root", app.dataRoot());
    report.insert("platform", QGuiApplication::platformName());
    report.insert("disposable_setup_wizard_dismissed", wizardDismissed);
    report.insert("checker_jar_path", app.getJarPath("JavaCheck.jar"));
    if (app.status() != Application::Initialized || !app.network() || !app.metacache()) {
        report.insert("passed", false);
        saveReport();
        return 2;
    }
    const auto harnessDir = QFileInfo(QCoreApplication::applicationDirPath()).canonicalFilePath();
    const bool isolated = QFileInfo(app.dataRoot()).canonicalFilePath() == QFileInfo(expectedRoot).canonicalFilePath() &&
                          app.accounts() && app.accounts()->count() == 0 && app.instances() && app.instances()->count() == 0 &&
                          QFileInfo(app.getJarPath("JavaCheck.jar")).canonicalFilePath() == expectedJar &&
                          expectedJar.startsWith(harnessDir + "/") &&
                          QFileInfo(harnessDir).dir().canonicalPath() == QFileInfo(expectedRoot).dir().canonicalPath();
    report.insert("account_count", app.accounts() ? app.accounts()->count() : -1);
    report.insert("instance_count", app.instances() ? app.instances()->count() : -1);
    report.insert("isolation_passed", isolated);
    if (!isolated) {
        report.insert("passed", false);
        saveReport();
        return 2;
    }

    QJsonArray replies;
    QObject::connect(app.network(), &QNetworkAccessManager::finished, &app, [&](QNetworkReply* reply) {
        replies.append(QJsonObject{{"url_without_query", reply->url().adjusted(QUrl::RemoveQuery).toString()},
                                   {"http_status", reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()},
                                   {"network_error", int(reply->error())}, {"error", reply->errorString()},
                                   {"from_cache", reply->attribute(QNetworkRequest::SourceIsFromCacheAttribute).toBool()}});
    });
    QFile manifestFile(qEnvironmentVariable("FANTASY_MANAGED_JAVA_MANIFEST"));
    if (!manifestFile.open(QIODevice::ReadOnly)) {
        report.insert("manifest_error", manifestFile.errorString());
        report.insert("passed", false);
        saveReport();
        return 3;
    }
    QJsonParseError manifestError;
    const auto manifest = QJsonDocument::fromJson(manifestFile.readAll(), &manifestError).object();
    QSet<int> majors;
    bool manifestValid = manifestError.error == QJsonParseError::NoError && manifest.value("runtimes").toArray().size() == 3;
    for (const auto& item : manifest.value("runtimes").toArray()) {
        const auto runtime = item.toObject();
        int major = runtime.value("major").toInt();
        const auto url = QUrl(runtime.value("package_url").toString());
        const auto hash = runtime.value("sha256").toString().toLatin1();
        manifestValid &= (major == 8 || major == 17 || major == 21) && !majors.contains(major) &&
                         url.scheme() == "https" && url.host() == "github.com" &&
                         url.path().startsWith(QString("/adoptium/temurin%1-binaries/releases/download/").arg(major)) &&
                         url.fileName().endsWith(".zip") && hash.size() == 64 && QByteArray::fromHex(hash).toHex() == hash &&
                         runtime.value("size").toInteger() > 0 && !runtime.value("expected_vendor").toString().isEmpty();
        majors.insert(major);
    }
    report.insert("manifest_valid", manifestValid);
    if (!manifestValid) {
        report.insert("passed", false);
        saveReport();
        return 3;
    }
    QJsonArray runtimes;
    bool passed = true;
    QString javaForErrors;
    int javaForErrorsMajor = 0;
    QString javaForErrorsVendor;
    int realDownloadCount = 0;
    for (const auto& item : manifest.value("runtimes").toArray()) {
        auto runtime = item.toObject();
        int major = runtime.value("major").toInt();
        auto url = QUrl(runtime.value("package_url").toString());
        auto expectedHash = runtime.value("sha256").toString();
        auto destination = QDir(app.dataRoot()).filePath(QString("java/temurin-jre%1").arg(major));
        const auto cachePath = app.metacache()->resolveEntry("java", url.fileName())->getFullPath();
        runtime.insert("cache_existed_before", QFileInfo::exists(cachePath));
        runtime.insert("destination_existed_before", QFileInfo::exists(destination));
        runtime.insert("download_task", runDownload(url, destination, expectedHash));
        runtime.insert("cache_path", cachePath);
        auto actualHash = QString::fromLatin1(sha256File(cachePath));
        runtime.insert("actual_sha256", actualHash);
        runtime.insert("actual_size", QFileInfo(cachePath).size());
        auto java = QDir(destination).filePath("bin/java.exe");
        auto javaw = QDir(destination).filePath("bin/javaw.exe");
        runtime.insert("java_exists", QFileInfo::exists(java));
        runtime.insert("javaw_exists", QFileInfo::exists(javaw));
        runtime.insert("java_checker", runChecker(java, major, runtime.value("expected_vendor").toString()));
        runtime.insert("javaw_checker", runChecker(javaw, major, runtime.value("expected_vendor").toString()));
        const auto download = runtime.value("download_task").toObject();
        bool networkObserved = false;
        for (const auto& item : download.value("network_replies").toArray()) {
            const auto reply = item.toObject();
            const auto host = QUrl(reply.value("url_without_query").toString()).host();
            networkObserved |= (host == "github.com" || host == "release-assets.githubusercontent.com") &&
                               reply.value("http_status").toInt() == 200 && reply.value("network_error").toInt(-1) == 0 &&
                               !reply.value("from_cache").toBool();
        }
        runtime.insert("uncached_archive_network_observed", networkObserved);
        realDownloadCount += networkObserved ? 1 : 0;
        const auto expectedVersion = runtime.value("version_metadata").toObject().value("openjdk_version").toString().section('+', 0, 0).section('-', 0, 0);
        runtime.insert("expected_checker_version", expectedVersion);
        bool runtimePassed = download.value("success").toBool() && download.value("task_finished").toBool() &&
                              !download.value("task_running").toBool() && !download.value("timed_out").toBool() &&
                              download.value("finished_signal_count").toInt() == 1 &&
                              download.value("progress_signal_count").toInt() > 0 && download.value("step_progress_signal_count").toInt() > 0 &&
                              !runtime.value("cache_existed_before").toBool() && !runtime.value("destination_existed_before").toBool() &&
                              networkObserved && runtime.value("java_exists").toBool() && runtime.value("javaw_exists").toBool() &&
                              actualHash == expectedHash && QFileInfo(cachePath).size() == runtime.value("size").toInteger() &&
                              runtime.value("java_checker").toObject().value("passed").toBool() &&
                              runtime.value("javaw_checker").toObject().value("passed").toBool() && !expectedVersion.isEmpty() &&
                              runtime.value("java_checker").toObject().value("version").toString() == expectedVersion &&
                              runtime.value("javaw_checker").toObject().value("version").toString() == expectedVersion;
        runtime.insert("passed", runtimePassed);
        passed &= runtimePassed;
        if (runtimePassed && javaForErrors.isEmpty()) {
            javaForErrors = java;
            javaForErrorsMajor = major;
            javaForErrorsVendor = runtime.value("expected_vendor").toString();
        }
        runtimes.append(runtime);
        report.insert("runtimes", runtimes);
        report.insert("network_replies", replies);
        saveReport();
        std::cout << "JRE " << major << ": " << (runtimePassed ? "PASS" : "FAIL") << std::endl;
    }

    // Local HTTP negatives still use the original Application network and task classes.
    // They need no additional vendor downloads and never populate a valid runtime.
    QTcpServer server;
    const bool serverListening = server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server, &QTcpServer::newConnection, &app, [&] {
        while (server.hasPendingConnections()) {
            auto* socket = server.nextPendingConnection();
            QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                auto input = socket->readAll();
                bool missing = input.contains("/missing.zip");
                QByteArray body = missing ? "missing" : "deliberately not a zip";
                socket->write((missing ? QByteArray("HTTP/1.1 404 Not Found\r\n") : QByteArray("HTTP/1.1 200 OK\r\n")) +
                              "Content-Type: application/zip\r\nContent-Length: " + QByteArray::number(body.size()) +
                              "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
            QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    });
    auto localUrl = [&](const QString& name) { return QUrl(QString("http://127.0.0.1:%1/%2").arg(server.serverPort()).arg(name)); };
    auto correctInvalidHash = QString::fromLatin1(QCryptographicHash::hash("deliberately not a zip", QCryptographicHash::Sha256).toHex());
    QJsonObject negatives;
    rejectNegativeRetryDialogs = true;
    negatives.insert("http_404", runDownload(localUrl("missing.zip"), QDir(app.dataRoot()).filePath("negative/http404"), "", 30000));
    negatives.insert("checksum_mismatch", runDownload(localUrl("wrong-checksum.zip"), QDir(app.dataRoot()).filePath("negative/badhash"), QString(64, '0'), 30000));
    negatives.insert("invalid_archive", runDownload(localUrl("invalid.zip"), QDir(app.dataRoot()).filePath("negative/badzip"), correctInvalidHash, 30000));
    negatives.insert("missing_java_executable", runChecker(QDir(app.dataRoot()).filePath("does-not-exist/javaw.exe"), 21, "Eclipse Adoptium"));
    bool negativePassed = serverListening;
    for (const auto& name : {"http_404", "checksum_mismatch", "invalid_archive"}) {
        const auto outcome = negatives.value(name).toObject();
        bool specificFailure = false;
        if (QString(name) == "http_404") {
            for (const auto& item : outcome.value("network_replies").toArray())
                specificFailure |= item.toObject().value("http_status").toInt() == 404;
        } else if (QString(name) == "checksum_mismatch") {
            specificFailure = outcome.value("failure_reason").toString().contains(QString(64, '0')) &&
                              outcome.value("failure_reason").toString().contains(correctInvalidHash);
        } else {
            const auto cached = app.metacache()->resolveEntry("java", "invalid.zip")->getFullPath();
            specificFailure = sha256File(cached) == correctInvalidHash.toLatin1() &&
                              outcome.value("failure_reason").toString().contains("archive", Qt::CaseInsensitive);
        }
        auto annotated = outcome;
        annotated.insert("passed", downloadFailurePassed(outcome) && specificFailure);
        negatives.insert(name, annotated);
        negativePassed &= annotated.value("passed").toBool();
    }
    auto missingExe = negatives.value("missing_java_executable").toObject();
    missingExe.insert("expected_failure_passed", checkerErrorPassed(missingExe));
    negatives.insert("missing_java_executable", missingExe);
    negativePassed &= missingExe.value("expected_failure_passed").toBool();
    negatives.insert("retry_dialogs_rejected", rejectedRetryDialogs);

    // Verify missing-JavaCheck.jar completion using ONLY our copied harness jar.
    auto jar = app.getJarPath("JavaCheck.jar");
    const auto jarHashBefore = sha256File(jar);
    if (!javaForErrors.isEmpty() && !jar.isEmpty() && QFileInfo(jar).canonicalFilePath() == expectedJar &&
        expectedJar.startsWith(harnessDir + "/") && !QFileInfo::exists(jar + ".harness-hidden") &&
        QFile::rename(jar, jar + ".harness-hidden")) {
        auto missingJar = runChecker(javaForErrors, javaForErrorsMajor, javaForErrorsVendor, 3000);
        missingJar.insert("jar_absent_confirmed", app.getJarPath("JavaCheck.jar").isEmpty());
        missingJar.insert("copied_harness_jar_restored", QFile::rename(jar + ".harness-hidden", jar));
        missingJar.insert("restored_jar_sha256_matches", !jarHashBefore.isEmpty() && sha256File(jar) == jarHashBefore);
        missingJar.insert("diagnostic_matches", missingJar.value("stderr").toString() ==
                                                  JavaChecker::tr("Java checker library could not be found. Please check your installation."));
        negatives.insert("missing_checker_jar", missingJar);
    }
    auto jarIssue = negatives.value("missing_checker_jar").toObject();
    bool missingJarHandled = checkerErrorPassed(jarIssue) && jarIssue.value("task_finished").toBool() &&
                              jarIssue.value("jar_absent_confirmed").toBool() && jarIssue.value("diagnostic_matches").toBool() &&
                              jarIssue.value("copied_harness_jar_restored").toBool() && jarIssue.value("restored_jar_sha256_matches").toBool();
    jarIssue.insert("expected_failure_passed", missingJarHandled);
    negatives.insert("missing_checker_jar", jarIssue);
    negatives.insert("expected_failures_reported", negativePassed && missingJarHandled);
    report.insert("negative_cases", negatives);
    report.insert("network_replies", replies);
    report.insert("completed_utc", utc());
    report.insert("uncached_archive_download_count", realDownloadCount);
    passed &= realDownloadCount == 3 && runtimes.size() == 3;
    report.insert("managed_runtime_tests_passed", passed);
    report.insert("download_and_executable_error_tests_passed", negativePassed);
    report.insert("all_negative_tests_passed", negativePassed && missingJarHandled);
    report.insert("missing_checker_jar_handled", missingJarHandled);
    report.insert("passed", passed && negativePassed && missingJarHandled);
    report.insert("missing_checker_jar_behavior", "JavaChecker emits an error result and completes when JavaCheck.jar is missing.");
    saveReport();
    std::cout << "Negative cases: " << (negativePassed && missingJarHandled ? "PASS" : "FAIL") << std::endl;
    std::cout << "Report: " << reportPath.toStdString() << std::endl;
    return passed && negativePassed && missingJarHandled ? 0 : 1;
}
