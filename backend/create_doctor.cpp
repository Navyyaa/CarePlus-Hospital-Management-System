
#include <iostream>
#include <string>
#include <cstdlib>
#include <cstring>
#include <mysql/mysql.h>
#include <argon2.h>
#include <unistd.h>
#include <openssl/rand.h>
int main() {
    std::string name, email, phone, specialization;

    std::cout << "CAREPLUS - CREATE DOCTOR ACCOUNT\n\n";

    std::cout << "Doctor Name: ";
    std::getline(std::cin, name);

    std::cout << "Doctor Email: ";
    std::getline(std::cin, email);

    std::cout << "Phone Number: ";
    std::getline(std::cin, phone);

    std::cout << "Specialization: ";
    std::getline(std::cin, specialization);

    if (name.empty() || email.empty() || specialization.empty()) {
        std::cout << "Required fields cannot be empty.\n";
        return 1;
    }

    char* passwordInput = getpass("Create Doctor Password: ");

    if (!passwordInput || strlen(passwordInput) < 8 ||
        strlen(passwordInput) > 128) {
        std::cout << "Password must be 8-128 characters.\n";
        return 1;
    }

    char hash[256]{};

unsigned char salt[16];

if (RAND_bytes(salt, sizeof(salt)) != 1) {
    std::cout << "Salt generation failed.\n";
    memset(passwordInput, 0, strlen(passwordInput));
    return 1;
}

int hashResult = argon2id_hash_encoded(
    2, 19456, 1,
    passwordInput, strlen(passwordInput),
    reinterpret_cast<const char*>(salt),
    sizeof(salt),
    32,
    hash, sizeof(hash)
);

    memset(passwordInput, 0, strlen(passwordInput));

    if (hashResult != ARGON2_OK) {
        std::cout << "Password hashing failed.\n";
        return 1;
    }

    const char* host = getenv("DB_HOST");
    const char* user = getenv("DB_USER");
    const char* dbPassword = getenv("DB_PASSWORD");
    const char* database = getenv("DB_NAME");
    const char* portText = getenv("DB_PORT");

    if (!host || !user || !dbPassword || !database || !portText) {
        std::cout << "Database environment variables missing.\n";
        return 1;
    }

    MYSQL* conn = mysql_init(nullptr);

    if (!conn || !mysql_real_connect(
        conn, host, user, dbPassword,
        database, atoi(portText), nullptr, 0
    )) {
        std::cout << "Database connection failed.\n";
        if (conn) mysql_close(conn);
        return 1;
    }

    const char* query =
        "INSERT INTO doctors "
        "(full_name, email, phone, specialization, password_hash) "
        "VALUES (?, ?, ?, ?, ?)";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt || mysql_stmt_prepare(stmt, query, strlen(query))) {
        std::cout << "Query preparation failed.\n";
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        return 1;
    }

    MYSQL_BIND params[5]{};

    std::string values[] = {
        name, email, phone, specialization, hash
    };

    for (int i = 0; i < 5; i++) {
        params[i].buffer_type = MYSQL_TYPE_STRING;
        params[i].buffer = values[i].data();
        params[i].buffer_length = values[i].size();
    }

    bool success =
        mysql_stmt_bind_param(stmt, params) == 0 &&
        mysql_stmt_execute(stmt) == 0;

    if (success) {
        std::cout << "\nDoctor account created successfully!\n";
    } else {
        std::cout << "\nCould not create doctor account.\n";
        std::cout << "Check whether the email already exists.\n";
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return success ? 0 : 1;
}
