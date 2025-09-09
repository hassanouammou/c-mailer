#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <curl/curl.h>

#ifdef _WIN32
#include <direct.h>
#define mkdir _mkdir
#else
#include <unistd.h>
#include <sys/stat.h>
#include <pwd.h>
#endif

// Buffer Sizes
#define MAX_PATH_LEN 512
#define MAX_FULLNAME_LEN 50
#define MAX_EMAIL_LEN 50
#define MAX_SMTP_LEN 100
#define MAX_PASS_LEN 100
#define MAX_RECIPIENT_LEN 100
#define MAX_SUBJECT_LEN 100
#define MAX_BODY_LEN 2000
#define MAX_LINE_LEN 256
#define MAX_MESSAGE_LEN 5000
#define MAX_CMD_LEN 20
#define NUM_CREDENTIAL_FIELDS 4

// ANSI Colors
#define COLOR_RESET  "\x1b[0m"
#define COLOR_GREEN  "\x1b[32m"
#define COLOR_CYAN   "\x1b[36m"
#define COLOR_YELLOW "\x1b[33m"
#define COLOR_RED    "\x1b[31m"
#define COLOR_BOLD   "\x1b[1m"

typedef struct EmailUploadStatus {
    size_t bytes_sent;
    const char* full_email_message;
} EmailUploadStatus;

void Trim(char* buffer) {
    size_t len = strlen(buffer);
    while (len > 0 && (buffer[len - 1] == '\n' || buffer[len - 1] == '\r' || buffer[len - 1] == ' ')) {
        buffer[--len] = '\0';
    }
}

void Prompt(const char* label, char* buffer, size_t size) {
    fprintf(stdout, COLOR_CYAN "%s" COLOR_RESET, label);
    fgets(buffer, size, stdin);
    Trim(buffer);
}

void ClearTerminal() {
    #define CLEAR_TERMINAL "\033[2J\033[H"
    fprintf(stdout, CLEAR_TERMINAL);
}

// Cross-platform get home directory
const char* GetHomeDir() {
#ifdef _WIN32
    return getenv("USERPROFILE");
#else
    const char* home = getenv("HOME");
    if (!home) home = getpwuid(getuid())->pw_dir;
    return home;
#endif
}

// Ensure ~/.c-mailer/ directory exists
void EnsureConfigDirExists() {
    char config_dir[MAX_PATH_LEN];
    snprintf(config_dir, sizeof(config_dir), "%s/.C-Mailer", GetHomeDir());
    mkdir(config_dir
#ifndef _WIN32
    , 0700
#endif
    );
}

// Get path to ~/.C-Mailer/credentials.txt
void GetCredentialsPath(char* path, size_t size) {
    snprintf(path, size, "%s/.C-Mailer/credentials.txt", GetHomeDir());
}

static size_t PayloadSource(char* dest, size_t size, size_t nmemb, void* userp) {
    EmailUploadStatus* upload_ctx = (EmailUploadStatus*) userp;
    size_t buffer_size = size * nmemb;
    const char* remaining = upload_ctx->full_email_message + upload_ctx->bytes_sent;
    size_t len = strlen(remaining);

    if (len == 0) return 0;
    if (len > buffer_size) len = buffer_size;

    memcpy(dest, remaining, len);
    upload_ctx->bytes_sent += len;
    return len;
}

int LoadOrCreateCredentials(const char* path, char* fullname, char* email, char* smtp, char* pass) {
    FILE* file = fopen(path, "a+");
    if (!file) {
        fprintf(stderr, COLOR_RED "Failed to open credentials file\n" COLOR_RESET);
        return 0;
    }

    char buffer[MAX_SMTP_LEN];
    int count = 0;
    rewind(file);
    while (fgets(buffer, sizeof(buffer), file)) count++;

    if (count != NUM_CREDENTIAL_FIELDS) {
        fprintf(stdout, COLOR_YELLOW "⚠️  No saved user found. Let's set you up:\n" COLOR_RESET);
        Prompt("> Full Name: ", fullname, MAX_FULLNAME_LEN);
        Prompt("> Email: ", email, MAX_EMAIL_LEN);
        Prompt("> SMTP URL (e.g. smtps://smtp.gmail.com:465): ", smtp, MAX_SMTP_LEN);
        Prompt("> App Password: ", pass, MAX_PASS_LEN);

        fprintf(stdout, COLOR_BOLD COLOR_YELLOW "\nATTENTION: Votre mot de passe sera stocké en texte clair dans le fichier credentials.txt.\n"
                       "Pour des raisons de sécurité, veuillez utiliser un mot de passe d'application unique.\n\n" COLOR_RESET);

        fprintf(file, "%s\n%s\n%s\n%s\n", fullname, email, smtp, pass);
        fprintf(stdout, 
            COLOR_GREEN "✅ Credentials saved!"
            COLOR_CYAN " (for any change, check: %s)\n\n" COLOR_RESET
        , path);
    }

    rewind(file);
    fgets(fullname, MAX_FULLNAME_LEN, file); Trim(fullname);
    fgets(email, MAX_EMAIL_LEN, file);    Trim(email);
    fgets(smtp, MAX_SMTP_LEN, file);    Trim(smtp);
    fgets(pass, MAX_PASS_LEN, file);    Trim(pass);
    fclose(file);
    return 1;
}

void SendEmail(const char* from, const char* smtp, const char* password) {
    char to[MAX_RECIPIENT_LEN], subject[MAX_SUBJECT_LEN], body[MAX_BODY_LEN] = "", line[MAX_LINE_LEN];

    Prompt("> To: ", to, sizeof(to));
    Prompt("> Subject: ", subject, sizeof(subject));

    fprintf(stdout, COLOR_CYAN "> Write your message below (type 'save' to send):\n" COLOR_RESET);
    while (1) {
        fgets(line, sizeof(line), stdin);
        Trim(line);
        if (strcmp(line, "save") == 0) break;
        strncat(body, line, MAX_BODY_LEN - strlen(body) - 1);
        strncat(body, "\n", MAX_BODY_LEN - strlen(body) - 1);
    }

    char message[MAX_MESSAGE_LEN];
    snprintf(message, sizeof(message),
        "To: %s\r\n"
        "From: %s\r\n"
        "Subject: %s\r\n"
        "\r\n"
        "%s\r\n",
        to, from, subject, body);

    CURL* curl = curl_easy_init();
    if (!curl) {
        fprintf(stderr, COLOR_RED "curl init failed\n" COLOR_RESET);
        return;
    }

    struct curl_slist* recipients = NULL;
    EmailUploadStatus upload_ctx = {0, message};

    curl_easy_setopt(curl, CURLOPT_URL, smtp);
    curl_easy_setopt(curl, CURLOPT_USERNAME, from);
    curl_easy_setopt(curl, CURLOPT_PASSWORD, password);
    curl_easy_setopt(curl, CURLOPT_USE_SSL, (long)CURLUSESSL_ALL);
    curl_easy_setopt(curl, CURLOPT_MAIL_FROM, from);
    recipients = curl_slist_append(recipients, to);
    curl_easy_setopt(curl, CURLOPT_MAIL_RCPT, recipients);
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, PayloadSource);
    curl_easy_setopt(curl, CURLOPT_READDATA, &upload_ctx);
    curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        fprintf(stderr, COLOR_RED "❌ Send failed: %s\n" COLOR_RESET, curl_easy_strerror(res));
    } else {
        fprintf(stdout, COLOR_GREEN "✅ Email sent successfully!\n" COLOR_RESET);
    }

    curl_slist_free_all(recipients);
    curl_easy_cleanup(curl);
}

void HelpPage() {
    fprintf(stdout, COLOR_BOLD COLOR_CYAN
        "\nAvailable commands:\n"
        "  " COLOR_YELLOW "send  " COLOR_RESET "  - Compose and send a new email\n" 
        "  " COLOR_YELLOW "whoami" COLOR_RESET "  - Show credentials path\n" 
        "  " COLOR_YELLOW "clear " COLOR_RESET "  - Clear the terminal screen\n"
        "  " COLOR_YELLOW "help  " COLOR_RESET "  - Show this help page again\n"
        "  " COLOR_YELLOW "exit  " COLOR_RESET "  - Exit the c-mailer program\n\n"
    COLOR_RESET);
}

void PrintBanner() {
    fprintf(stdout,
        "\n                                        \n"
        "   _____      __  __       _ _            \n"
        "  / ____|    |  \\/  |     (_) |          \n"
        " | |   ______| \\  / | __ _ _| | ___ _ __ \n"
        " | |  |______| |\\/| |/ _` | | |/ _ \\ '__|\n"
        " | |____     | |  | | (_| | | |  __/ |   \n"
        "  \\_____|    |_|  |_|\\__,_|_|_|\\___|_|   \n"
        "                                         \n"
        "             By Hassan Ouammou           \n"
    );
}


int main() {
    PrintBanner();
    char credentials_path[MAX_PATH_LEN];
    EnsureConfigDirExists();
    GetCredentialsPath(credentials_path, sizeof(credentials_path));

    char fullname[MAX_FULLNAME_LEN], email[MAX_EMAIL_LEN], smtp[MAX_SMTP_LEN], pass[MAX_PASS_LEN];
    if (!LoadOrCreateCredentials(credentials_path, fullname, email, smtp, pass)) return 1;

    fprintf(stdout, COLOR_BOLD COLOR_GREEN "\nWelcome, %s!\n" COLOR_RESET, fullname);
    HelpPage();

    char command[MAX_CMD_LEN];
    while (1) {
        fprintf(stdout, COLOR_YELLOW "c-mailer> " COLOR_RESET);
        fgets(command, sizeof(command), stdin);
        Trim(command);

        if (strcmp(command, "send") == 0) {
            SendEmail(email, smtp, pass);
        } else if (strcmp(command, "whoami") == 0) {
            fprintf(stdout, COLOR_CYAN "> Full name        " COLOR_RESET "%s\n", fullname);
            fprintf(stdout, COLOR_CYAN "> Email            " COLOR_RESET "%s\n", email);
            fprintf(stdout, COLOR_CYAN "> SMTP             " COLOR_RESET "%s\n", smtp);
            fprintf(stdout, COLOR_CYAN "> App Pass         " COLOR_RESET "%s\n", pass);
            fprintf(stdout, COLOR_CYAN "> Credentials path " COLOR_RESET "%s\n", credentials_path);
        } else if (strcmp(command, "clear") == 0) {
            ClearTerminal();
        } else if (strcmp(command, "help") == 0) {
            HelpPage();
        } else if (strcmp(command, "exit") == 0) {
            break;
        } else {
            fprintf(stderr, COLOR_RED "Unknown command. Try 'send', 'help', or 'exit'.\n" COLOR_RESET);
        }
    }

    return 0;
}
