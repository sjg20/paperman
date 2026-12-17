/*
License: GPL-2
  An electronic filing cabinet: scan, print, stack, arrange
 Copyright (C) 2009 Simon Glass, chch-kiwi@users.sourceforge.net
 .
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.
 .
 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.
 .
 You should have received a copy of the GNU General Public License
 along with this program; if not, write to the Free Software
 Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301 USA

X-Comment: On Debian GNU/Linux systems, the complete text of the GNU General
 Public License can be found in the /usr/share/common-licenses/GPL file.
*/
/*
   Project:    Paperman
   File:       paperman-server.cpp

   Main entry point for the Paperman search server.
*/

#include "builddate.h"
#include "config.h"
#include <QSocketNotifier>

#include "demoserver.h"
#include "searchserver.h"
#include "userstore.h"
#ifdef HAVE_VAULT
#include "vaultserver.h"
#endif

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QDebug>
#include <cstdio>
#include <cstring>
#include <iostream>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#define isatty _isatty
#else
#include <csignal>
#include <termios.h>
#include <unistd.h>
#endif

#ifndef _WIN32
static int quitPipe[2];

static void onQuitSignal(int)
{
    char ch = 1;

    // all a signal handler may safely do: say so to the event loop
    (void)!write(quitPipe[1], &ch, 1);
}
#endif


/* Quit the event loop on SIGTERM or SIGINT, as systemd stops a service,
 * rather than being killed: the demo's sessions are then ended and their
 * copies deleted, as the server is destroyed */
static void quitOnSignals(QCoreApplication &app)
{
#ifndef _WIN32
    if (pipe(quitPipe))
        return;

    auto *notifier = new QSocketNotifier(quitPipe[0], QSocketNotifier::Read,
                                         &app);

    QObject::connect(notifier, &QSocketNotifier::activated, &app,
                     &QCoreApplication::quit);

    struct sigaction act = {};

    act.sa_handler = onQuitSignal;
    sigemptyset(&act.sa_mask);
    sigaction(SIGTERM, &act, nullptr);
    sigaction(SIGINT, &act, nullptr);
#else
    Q_UNUSED(app);
#endif
}


void printUsage(const char *progName)
{
    std::cout << "Usage: " << progName << " [options] <repository-path>...\n"
              << "       " << progName << " useradd <name>\n"
              << "       " << progName << " passwd <name>\n"
              << "       " << progName << " userdel <name>\n"
              << "       " << progName << " usermod <name> [--repos R1,R2,..|all]\n"
              << "       " << progName << " userlist\n"
              << "       " << progName << " --vault <dir> [options]\n"
              << "       " << progName << " --vault <dir> useradd|userdel|usermod|userlist ...\n"
              << "\n"
              << "Options:\n"
              << "  -p, --port <port>    Port to listen on (default: 8080)\n"
              << "  -C, --no-cache       Skip building file cache at startup\n"
              << "  -i, --index          Keep an index of the text on the pages,\n"
              << "                       so that clients can search it\n"
              << "  -w, --web <dir>      Serve the desktop built for a browser,\n"
              << "                       which is in <dir>, at /app/\n"
              << "  -d, --data-dir <dir> Keep the server's text indexes, caches\n"
              << "                       and temporary files in <dir>\n"
              << "  -r, --read-pages <n> Read the pages of every stack in the\n"
              << "                       background (OCR), n stacks at a time,\n"
              << "                       keeping the words with the pages\n"
              << "  --demo <dir>         Serve a demo: each name and password\n"
              << "                       logged in with gets a copy of the\n"
              << "                       repository of its own, kept in <dir>\n"
              << "                       until it is quiet for a while, which\n"
              << "                       logging in with them again joins.\n"
              << "                       It listens on the loopback address only\n"
              << "  --demo-password <pw> Let only this password log in\n"
              << "                       (default: any)\n"
              << "  --demo-sessions <n>  Sessions at once (default: 100)\n"
              << "  --demo-idle <min>    Minutes a session may go unused, with\n"
              << "                       nothing asked of it (default: 60)\n"
              << "  --demo-lifetime <h>  Hours a session may last (default: 24)\n"
              << "  --demo-space <mb>    Space for each session (default: 200)\n"
              << "  --vault <dir>        Serve one customer's papers, kept\n"
              << "                       encrypted in <dir> with gocryptfs and\n"
              << "                       unlocked only by their logins; users\n"
              << "                       are added with an invite code, which\n"
              << "                       they choose a password with. It listens\n"
              << "                       on the loopback address only\n"
              << "  --lock-after <min>   Lock the papers once they have not been\n"
              << "                       used for this long (default: 60)\n"
              << "  -h, --help           Show this help message\n"
              << "\n"
              << "A repository may be a folder within another, to give a user\n"
              << "that folder alone with 'usermod <name> --repos <folder>'.\n"
              << "\n"
              << "Example:\n"
              << "  " << progName << " -p 9000 /home/user/Documents\n"
              << "  " << progName << " useradd alice\n"
              << std::endl;
}


/* Read a line from stdin with terminal echo disabled (interactive
 * password entry).  Returns the line without the trailing newline.
 * Empty on EOF. */
static QString readPasswordHidden(const QString &prompt)
{
    std::cout << prompt.toStdString() << std::flush;

    bool echoToggled = false;
#ifdef Q_OS_WIN
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD oldMode = 0;
    if (isatty(fileno(stdin)) && GetConsoleMode(hin, &oldMode)) {
        if (SetConsoleMode(hin, oldMode & ~ENABLE_ECHO_INPUT))
            echoToggled = true;
    }
#else
    termios oldt;
    if (isatty(fileno(stdin)) && tcgetattr(fileno(stdin), &oldt) == 0) {
        termios newt = oldt;
        newt.c_lflag &= ~(tcflag_t)ECHO;
        if (tcsetattr(fileno(stdin), TCSANOW, &newt) == 0)
            echoToggled = true;
    }
#endif

    char buf[256];
    QString line;
    if (fgets(buf, sizeof(buf), stdin)) {
        line = QString::fromLocal8Bit(buf);
        if (line.endsWith('\n'))
            line.chop(1);
    }

    if (echoToggled) {
#ifdef Q_OS_WIN
        SetConsoleMode(hin, oldMode);
#else
        tcsetattr(fileno(stdin), TCSANOW, &oldt);
#endif
        std::cout << "\n";
    }
    return line;
}


/* Prompt twice and confirm.  Empty input or mismatch aborts. */
static bool promptNewPassword(QString &out)
{
    QString first = readPasswordHidden("New password: ");
    if (first.isEmpty()) {
        std::cerr << "Aborted: empty password\n";
        return false;
    }
    QString second = readPasswordHidden("Confirm password: ");
    if (first != second) {
        std::cerr << "Aborted: passwords do not match\n";
        return false;
    }
    out = first;
    return true;
}


/* The customer's folder given with --vault, or empty */
static QString s_vaultDir;


/* The users: the customer's, with --vault, else the server's */
static UserStore users()
{
#ifdef HAVE_VAULT
    UserStore store = s_vaultDir.isEmpty()
        ? UserStore() : UserStore(VaultServer::usersPath(s_vaultDir));
#else
    UserStore store;
#endif

    return store;
}


static int cmdUserAdd(const QString &name)
{
    UserStore store = users();

    if (!s_vaultDir.isEmpty()) {
        QString code;

        /* the customer chooses their password, so that whoever runs the
           server never knows it */
        if (!store.addInvite(name, code)) {
            std::cerr << "Cannot add user '" << name.toStdString() << "'\n";
            return 1;
        }
        std::cout << "Invited '" << name.toStdString() << "' with the code "
                  << code.toStdString() << "\n"
                  << "They enter it, with their name, when they first "
                     "connect, and choose a password\n";
        return 0;
    }
    if (store.hasUser(name)) {
        std::cerr << "User '" << name.toStdString() << "' already exists\n";
        return 1;
    }
    QString password;
    if (!promptNewPassword(password))
        return 1;
    if (!store.addUser(name, password)) {
        std::cerr << "Failed to add user\n";
        return 1;
    }
    std::cout << "Added user '" << name.toStdString() << "' to "
              << store.filePath().toStdString() << "\n";
    return 0;
}


static int cmdPasswd(const QString &name)
{
    if (!s_vaultDir.isEmpty()) {
        std::cerr << "The password opens the customer's key, so only they "
                     "can change it, when logged in, or reset it with their "
                     "recovery code\n";
        return 1;
    }

    UserStore store = users();
    if (!store.hasUser(name)) {
        std::cerr << "User '" << name.toStdString() << "' not found\n";
        return 1;
    }
    QString password;
    if (!promptNewPassword(password))
        return 1;
    if (!store.setPassword(name, password)) {
        std::cerr << "Failed to set password\n";
        return 1;
    }
    std::cout << "Password updated for '" << name.toStdString() << "'\n";
    return 0;
}


static int cmdUserDel(const QString &name)
{
    UserStore store = users();
    if (!store.delUser(name)) {
        std::cerr << "User '" << name.toStdString() << "' not found\n";
        return 1;
    }
    std::cout << "Removed user '" << name.toStdString() << "'\n";
    return 0;
}


static int cmdUserList()
{
    UserStore store = users();
    for (const QString &name : store.userNames()) {
        const UserStore::User *u = store.lookup(name);
        QString repos = u->repos.isEmpty()
                            ? QStringLiteral("(all)")
                            : u->repos.join(',');
        std::cout << name.toStdString() << "\trepos="
                  << repos.toStdString()
                  << (u->invite.isEmpty() ? "" : "\tinvited") << "\n";
    }
    return 0;
}


static int cmdUserMod(const QString &name, const QStringList &extraArgs)
{
    UserStore store = users();
    if (!store.hasUser(name)) {
        std::cerr << "User '" << name.toStdString() << "' not found\n";
        return 1;
    }
    for (int i = 0; i < extraArgs.size(); i++) {
        if (extraArgs[i] == "--repos" && i + 1 < extraArgs.size()) {
            QString value = extraArgs[++i];
            QStringList repos;
            if (value != "all")
                repos = value.split(',', Qt::SkipEmptyParts);
            if (!store.setRepos(name, repos)) {
                std::cerr << "Failed to update repos\n";
                return 1;
            }
        } else {
            std::cerr << "Unknown usermod option: "
                      << extraArgs[i].toStdString() << "\n";
            return 1;
        }
    }
    std::cout << "Updated user '" << name.toStdString() << "'\n";
    return 0;
}

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);

    // Parse command line arguments
    QStringList args = app.arguments();

    /* --vault picks the customer's folder, for the user commands too */
    int vaultArg = args.indexOf("--vault");
#ifndef HAVE_VAULT
    if (vaultArg > 0) {
        std::cerr << "Error: --vault needs Linux\n";
        return 1;
    }
#endif
    if (vaultArg > 0) {
        if (vaultArg + 1 >= args.size()) {
            std::cerr << "Error: --vault needs the customer's folder\n";
            return 1;
        }
        s_vaultDir = QFileInfo(args[vaultArg + 1]).absoluteFilePath();
        args.removeAt(vaultArg + 1);
        args.removeAt(vaultArg);
    }

    // User-management subcommands run and exit without starting the
    // server.  They accept no port/repository options.
    if (args.size() >= 2) {
        QString sub = args[1];
        if (sub == "useradd" || sub == "passwd" || sub == "userdel"
            || sub == "usermod" || sub == "userlist") {
            if (sub == "userlist")
                return cmdUserList();
            if (args.size() < 3) {
                std::cerr << "Error: " << sub.toStdString()
                          << " requires a username\n";
                return 1;
            }
            QString name = args[2];
            if (sub == "useradd")  return cmdUserAdd(name);
            if (sub == "passwd")   return cmdPasswd(name);
            if (sub == "userdel")  return cmdUserDel(name);
            if (sub == "usermod")  return cmdUserMod(name, args.mid(3));
        }
    }

    QStringList repositoryPaths;
    quint16 port = 8080;
    bool skipCache = false;
    int readWorkers = 0;
    bool textIndex = false;
    QString webDir;
    QString demoDir;
    QString demoPassword;
    QString dataDir;
    qint64 lockMs = 60 * 60000;
    DemoServer::Limits demoLimits;

    for (int i = 1; i < args.size(); i++) {
        if (args[i] == "-h" || args[i] == "--help") {
            printUsage(args[0].toUtf8().constData());
            return 0;
        }
        else if (args[i] == "-p" || args[i] == "--port") {
            if (i + 1 < args.size()) {
                bool ok;
                port = args[++i].toUShort(&ok);
                if (!ok || port == 0) {
                    std::cerr << "Error: Invalid port number" << std::endl;
                    return 1;
                }
            } else {
                std::cerr << "Error: --port requires an argument" << std::endl;
                return 1;
            }
        }
        else if (args[i] == "-C" || args[i] == "--no-cache") {
            skipCache = true;
        }
        else if (args[i] == "-i" || args[i] == "--index") {
            textIndex = true;
        }
        else if (args[i] == "-w" || args[i] == "--web") {
            if (i + 1 >= args.size() || !QFileInfo(args[i + 1]).isDir()) {
                std::cerr << "Error: --web needs the directory which holds "
                             "the desktop built for a browser" << std::endl;
                return 1;
            }
            webDir = QFileInfo(args[++i]).absoluteFilePath();
        }
        else if (args[i] == "-d" || args[i] == "--data-dir") {
            if (i + 1 >= args.size() || !QDir().mkpath(args[i + 1])) {
                std::cerr << "Error: --data-dir needs a directory which "
                             "can be made or written to" << std::endl;
                return 1;
            }
            dataDir = QFileInfo(args[++i]).absoluteFilePath();
        }
        else if (args[i] == "--lock-after") {
            bool ok = false;

            if (i + 1 < args.size())
                lockMs = args[++i].toLongLong(&ok) * 60000;
            if (!ok || lockMs < 60000) {
                std::cerr << "Error: --lock-after needs a number of minutes"
                          << std::endl;
                return 1;
            }
        }
        else if (args[i] == "-r" || args[i] == "--read-pages") {
            bool ok = false;

            if (i + 1 < args.size())
                readWorkers = args[++i].toInt(&ok);
            if (!ok || readWorkers < 1 || readWorkers > 256) {
                std::cerr << "Error: --read-pages needs a number of stacks "
                             "from 1 to 256" << std::endl;
                return 1;
            }
        }
        else if (args[i].startsWith("--demo")) {
            bool ok = true;

            if (i + 1 >= args.size()) {
                std::cerr << "Error: " << args[i].toStdString()
                          << " needs a value" << std::endl;
                return 1;
            }
            QString opt = args[i], val = args[++i];

            if (opt == "--demo")
                demoDir = val;
            else if (opt == "--demo-password")
                demoPassword = val;
            else if (opt == "--demo-sessions")
                demoLimits.sessions = val.toInt(&ok);
            else if (opt == "--demo-idle")
                demoLimits.idleMs = val.toLongLong(&ok) * 60000;
            else if (opt == "--demo-lifetime")
                demoLimits.lifetimeMs = val.toLongLong(&ok) * 3600000;
            else if (opt == "--demo-space")
                demoLimits.maxBytes = val.toLongLong(&ok) * 1024 * 1024;
            else
                ok = false;
            if (!ok || demoLimits.sessions < 1 || demoLimits.idleMs < 1
                || demoLimits.lifetimeMs < 1 || demoLimits.maxBytes < 1) {
                std::cerr << "Error: Invalid " << opt.toStdString()
                          << std::endl;
                return 1;
            }
        }
        else if (!args[i].startsWith('-')) {
            repositoryPaths << args[i];
        }
        else {
            std::cerr << "Error: Unknown option: " << args[i].toStdString() << std::endl;
            printUsage(args[0].toUtf8().constData());
            return 1;
        }
    }

#ifdef HAVE_VAULT
    if (!s_vaultDir.isEmpty()) {
        VaultServer::Options opts;
        QString error;

        if (!repositoryPaths.isEmpty() || !dataDir.isEmpty()
            || !webDir.isEmpty()) {
            std::cerr << "Error: --vault keeps the repositories and the "
                         "server's files in its folder, and cannot serve "
                         "the web build yet" << std::endl;
            return 1;
        }
        opts.textIndex = textIndex;
        opts.readWorkers = readWorkers;
        opts.lockMs = lockMs;

        VaultServer vault(s_vaultDir, port);

        vault.setOptions(opts);
        if (!vault.start(error)) {
            std::cerr << "Error: Cannot serve the encrypted papers: "
                      << error.toStdString() << std::endl;
            return 1;
        }
        std::cout << "Serving the encrypted papers in "
                  << s_vaultDir.toStdString() << " on 127.0.0.1:" << port
                  << std::endl;
        quitOnSignals(app);
        return app.exec();
    }
#endif

    // Validate the repository paths
    if (repositoryPaths.isEmpty()) {
        std::cerr << "Error: Repository path is required" << std::endl;
        printUsage(args[0].toUtf8().constData());
        return 1;
    }

    QStringList names;
    for (QString &path : repositoryPaths) {
        QDir repoDir(path);
        if (!repoDir.exists()) {
            std::cerr << "Error: Repository path does not exist: "
                      << path.toStdString() << std::endl;
            return 1;
        }
        path = repoDir.absolutePath();

        // clients and the users file know a repository by its name
        QString name = QFileInfo(path).fileName();
        if (names.contains(name)) {
            std::cerr << "Error: Two repositories are named "
                      << name.toStdString() << std::endl;
            return 1;
        }
        names << name;
    }
    QString repositoryPath = repositoryPaths.first();

    if (!demoDir.isEmpty() && repositoryPaths.size() > 1) {
        std::cerr << "Error: A demo serves one repository" << std::endl;
        return 1;
    }
    if (!dataDir.isEmpty())
        SearchServer::setDataDir(dataDir);
    if (!demoDir.isEmpty()) {
        DemoServer demo(repositoryPath, demoDir, demoPassword, port);
        QString error;

        demo.setLimits(demoLimits);
        if (!demo.start(error)) {
            std::cerr << "Error: Failed to start the demo: "
                      << error.toStdString() << std::endl;
            return 1;
        }
        std::cout << "Serving a demo of " << repositoryPath.toStdString()
                  << " on 127.0.0.1:" << port << ", with sessions in "
                  << demoDir.toStdString() << std::endl;
        quitOnSignals(app);
        return app.exec();
    }

    // Create and start server
    std::cout << "Starting Paperman Search Server v" CONFIG_version_str
              << " (built " SERVER_BUILD_DATE ")" << std::endl;
    for (const QString &path : repositoryPaths)
        std::cout << "Repository: " << path.toStdString() << std::endl;
    std::cout << "Port: " << port << std::endl;
    if (!dataDir.isEmpty())
        std::cout << "Data: " << dataDir.toStdString() << std::endl;

    SearchServer server(repositoryPaths, port, nullptr, skipCache);
    server.setReadPages(readWorkers);
    server.setTextIndex(textIndex);
    server.setWebDir(webDir);
    if (!server.start()) {
        std::cerr << "Error: Failed to start server" << std::endl;
        return 1;
    }

    std::cout << "\nServer is running!" << std::endl;
    std::cout << "Available endpoints:" << std::endl;
    std::cout << "  GET /status                      - Server status" << std::endl;
    std::cout << "  GET /repos                       - List all repositories" << std::endl;
    std::cout << "  GET /search?q=<pattern>          - Search for files" << std::endl;
    std::cout << "  GET /search?q=<pattern>&repo=<name>&path=<dir>&recursive=true" << std::endl;
    std::cout << "  GET /list?path=<dir>             - List files in directory" << std::endl;
    std::cout << "  GET /file?path=<file>&repo=<name>&type=<original|pdf> - Retrieve file content" << std::endl;
    std::cout << "\nPress Ctrl+C to stop the server" << std::endl;

    return app.exec();
}
