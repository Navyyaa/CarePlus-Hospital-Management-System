#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <array>
#include <unordered_map>
#include <mutex>
#include <ctime>
#include <stdexcept>
#include <httplib.h>
#include <mysql/mysql.h>
#include <nlohmann/json.hpp>
#include <argon2.h>
#include <openssl/rand.h>

using json = nlohmann::json;

// ---------------- CONFIGURATION ----------------

std::string envValue(const char* name, const char* fallback = "") {
    const char* value = std::getenv(name);
    return value ? value : fallback;
}

MYSQL* connectDatabase() {
    MYSQL* conn = mysql_init(nullptr);

    if (!conn) return nullptr;

    std::string host = envValue("DB_HOST");
    std::string user = envValue("DB_USER");
    std::string password = envValue("DB_PASSWORD");
    std::string database = envValue("DB_NAME");
    unsigned int port = std::stoi(envValue("DB_PORT", "3306"));

    mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4");

    if (!mysql_real_connect(
        conn,
        host.c_str(),
        user.c_str(),
        password.c_str(),
        database.c_str(),
        port,
        nullptr,
        0
    )) {
        std::cerr << "MySQL connection failed: "
                  << mysql_error(conn) << std::endl;
        mysql_close(conn);
        return nullptr;
    }

    return conn;
}

void sendJson(
    httplib::Response& res,
    const json& data,
    int status = 200
) {
    res.status = status;
    res.set_content(data.dump(), "application/json");
    res.set_header("Cache-Control", "no-store");
}

// ---------------- PASSWORD HASHING ----------------

std::string hashPassword(const std::string& password) {
    std::array<unsigned char, 16> salt{};
    std::array<char, 256> encodedHash{};

    if (RAND_bytes(salt.data(), salt.size()) != 1) {
        throw std::runtime_error("Secure random generation failed");
    }

    int result = argon2id_hash_encoded(
        2,
        19456,
        1,
        password.data(),
        password.size(),
        salt.data(),
        salt.size(),
        32,
        encodedHash.data(),
        encodedHash.size()
    );

    if (result != ARGON2_OK) {
        throw std::runtime_error("Password hashing failed");
    }

    return std::string(encodedHash.data());
}

// ---------------- REGISTRATION ----------------

bool savePatient(
    const std::string& fullName,
    const std::string& email,
    const std::string& phone,
    const std::string& dob,
    const std::string& gender,
    const std::string& passwordHash,
    unsigned int& errorCode
) {
    MYSQL* conn = connectDatabase();
    if (!conn) return false;

    const char* query =
        "INSERT INTO patients "
        "(full_name, email, phone, date_of_birth, gender, password_hash) "
        "VALUES (?, ?, ?, ?, ?, ?)";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt || mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    std::array<std::string, 6> values = {
        fullName, email, phone, dob, gender, passwordHash
    };

    MYSQL_BIND bind[6]{};
    unsigned long lengths[6]{};

    for (int i = 0; i < 6; i++) {
        lengths[i] = static_cast<unsigned long>(values[i].size());
        bind[i].buffer_type = MYSQL_TYPE_STRING;
        bind[i].buffer = const_cast<char*>(values[i].data());
        bind[i].buffer_length = lengths[i];
        bind[i].length = &lengths[i];
    }

    bool success =
        mysql_stmt_bind_param(stmt, bind) == 0 &&
        mysql_stmt_execute(stmt) == 0;

    if (!success) {
        errorCode = mysql_stmt_errno(stmt);
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return success;
}

// ---------------- SESSION MANAGEMENT ----------------

struct Session {
    int patientId;
    std::time_t expiresAt;
};

std::unordered_map<std::string, Session> sessions;
std::mutex sessionMutex;

// ---------------- DOCTOR SESSION ----------------

struct DoctorSession {
    int doctorId;
    std::time_t expiresAt;
};

std::unordered_map<std::string, DoctorSession> doctorSessions;
std::mutex doctorSessionMutex;

std::string createSessionToken() {
    std::array<unsigned char, 32> bytes{};

    if (RAND_bytes(bytes.data(), bytes.size()) != 1) {
        throw std::runtime_error("Session token generation failed");
    }

    const char* hex = "0123456789abcdef";
    std::string token;

    for (unsigned char byte : bytes) {
        token += hex[byte >> 4];
        token += hex[byte & 15];
    }

    return token;
}

void cleanupSessions() {
    std::lock_guard<std::mutex> lock(sessionMutex);
    std::time_t now = std::time(nullptr);

    for (auto it = sessions.begin(); it != sessions.end();) {
        if (it->second.expiresAt < now) {
            it = sessions.erase(it);
        } else {
            ++it;
        }
    }
}

std::string getCookie(
    const httplib::Request& req,
    const std::string& name
) {
    if (!req.has_header("Cookie")) return "";

    std::string cookies = req.get_header_value("Cookie");
    std::string target = name + "=";

    std::size_t position = cookies.find(target);

    if (position == std::string::npos) return "";

    position += target.size();

    std::size_t end = cookies.find(';', position);

    if (end == std::string::npos) {
        end = cookies.size();
    }

    return cookies.substr(position, end - position);
}

int getAuthenticatedPatient(const httplib::Request& req) {
    std::string token = getCookie(req, "careplus_session");

    if (token.empty()) return -1;

    std::lock_guard<std::mutex> lock(sessionMutex);

    auto it = sessions.find(token);

    if (it == sessions.end()) return -1;

    if (it->second.expiresAt < std::time(nullptr)) {
        sessions.erase(it);
        return -1;
    }

    return it->second.patientId;
}
// ---------------- DOCTOR SESSION MANAGEMENT ----------------

void cleanupDoctorSessions() {
    std::lock_guard<std::mutex> lock(doctorSessionMutex);
    std::time_t now = std::time(nullptr);

    for (auto it = doctorSessions.begin();
         it != doctorSessions.end();) {

        if (it->second.expiresAt < now) {
            it = doctorSessions.erase(it);
        } else {
            ++it;
        }
    }
}

int getAuthenticatedDoctor(const httplib::Request& req) {
    std::string token =
        getCookie(req, "careplus_doctor_session");

    if (token.empty()) return -1;

    std::lock_guard<std::mutex> lock(doctorSessionMutex);

    auto it = doctorSessions.find(token);

    if (it == doctorSessions.end()) return -1;

    if (it->second.expiresAt < std::time(nullptr)) {
        doctorSessions.erase(it);
        return -1;
    }

    return it->second.doctorId;
}

// ---------------- PATIENT LOGIN ----------------

bool verifyPatient(
    const std::string& email,
    const std::string& password,
    int& patientId
) {
    MYSQL* conn = connectDatabase();
    if (!conn) return false;

    const char* query =
        "SELECT patient_id, password_hash "
        "FROM patients WHERE email = ? LIMIT 1";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt || mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    MYSQL_BIND input[1]{};
    unsigned long emailLength = email.size();

    input[0].buffer_type = MYSQL_TYPE_STRING;
    input[0].buffer = const_cast<char*>(email.data());
    input[0].buffer_length = emailLength;
    input[0].length = &emailLength;

    if (mysql_stmt_bind_param(stmt, input) ||
        mysql_stmt_execute(stmt) ||
        mysql_stmt_store_result(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    int id = 0;
    char hash[256]{};
    unsigned long hashLength = 0;

    MYSQL_BIND output[2]{};

    output[0].buffer_type = MYSQL_TYPE_LONG;
    output[0].buffer = &id;

    output[1].buffer_type = MYSQL_TYPE_STRING;
    output[1].buffer = hash;
    output[1].buffer_length = sizeof(hash) - 1;
    output[1].length = &hashLength;

    bool valid = false;

    if (mysql_stmt_bind_result(stmt, output) == 0 &&
        mysql_stmt_fetch(stmt) == 0 &&
        hashLength > 0 &&
        hashLength < sizeof(hash)) {

        hash[hashLength] = '\0';

        if (argon2id_verify(
            hash,
            password.data(),
            password.size()
        ) == ARGON2_OK) {
            patientId = id;
            valid = true;
        }
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return valid;
}

// ---------------- DOCTOR LOGIN VERIFICATION ----------------

bool verifyDoctor(
    const std::string& email,
    const std::string& password,
    int& doctorId
) {
    MYSQL* conn = connectDatabase();
    if (!conn) return false;

    const char* query =
        "SELECT doctor_id, password_hash "
        "FROM doctors WHERE email = ? LIMIT 1";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt || mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    MYSQL_BIND input[1]{};
    unsigned long emailLength = email.size();

    input[0].buffer_type = MYSQL_TYPE_STRING;
    input[0].buffer = const_cast<char*>(email.data());
    input[0].buffer_length = emailLength;
    input[0].length = &emailLength;

    if (mysql_stmt_bind_param(stmt, input) ||
        mysql_stmt_execute(stmt) ||
        mysql_stmt_store_result(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    int id = 0;
    char hash[256]{};
    unsigned long hashLength = 0;

    MYSQL_BIND output[2]{};

    output[0].buffer_type = MYSQL_TYPE_LONG;
    output[0].buffer = &id;

    output[1].buffer_type = MYSQL_TYPE_STRING;
    output[1].buffer = hash;
    output[1].buffer_length = sizeof(hash) - 1;
    output[1].length = &hashLength;

    bool valid = false;

    if (mysql_stmt_bind_result(stmt, output) == 0 &&
        mysql_stmt_fetch(stmt) == 0 &&
        hashLength > 0 &&
        hashLength < sizeof(hash)) {

        hash[hashLength] = '\0';

        if (argon2id_verify(
            hash,
            password.data(),
            password.size()
        ) == ARGON2_OK) {
            doctorId = id;
            valid = true;
        }
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return valid;
}

// ---------------- PATIENT DASHBOARD DATA ----------------

json getPatientDetails(int patientId) {
    MYSQL* conn = connectDatabase();

    if (!conn) {
        throw std::runtime_error("Database unavailable");
    }

    const char* query =
        "SELECT full_name, email, phone, "
        "DATE_FORMAT(date_of_birth, '%Y-%m-%d'), gender "
        "FROM patients WHERE patient_id = ?";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt || mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Query preparation failed");
    }

    MYSQL_BIND input[1]{};
    input[0].buffer_type = MYSQL_TYPE_LONG;
    input[0].buffer = &patientId;

    if (mysql_stmt_bind_param(stmt, input) ||
        mysql_stmt_execute(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Patient query failed");
    }

    char name[101]{};
    char email[255]{};
    char phone[11]{};
    char dob[20]{};
    char gender[31]{};

    char* buffers[] = {name, email, phone, dob, gender};
    unsigned long capacities[] = {100, 254, 10, 19, 30};
    unsigned long lengths[5]{};

    MYSQL_BIND output[5]{};

    for (int i = 0; i < 5; i++) {
        output[i].buffer_type = MYSQL_TYPE_STRING;
        output[i].buffer = buffers[i];
        output[i].buffer_length = capacities[i];
        output[i].length = &lengths[i];
    }

    if (mysql_stmt_bind_result(stmt, output) ||
        mysql_stmt_fetch(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Patient record not found");
    }

    json result = {
        {"patientId", patientId},
        {"fullName", std::string(name, lengths[0])},
        {"email", std::string(email, lengths[1])},
        {"phone", std::string(phone, lengths[2])},
        {"dob", std::string(dob, lengths[3])},
        {"gender", std::string(gender, lengths[4])}
    };

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return result;
}


 // ---------------- DOCTOR PROFILE DATA ----------------

json getDoctorDetails(int doctorId) {
    MYSQL* conn = connectDatabase();

    if (!conn) {
        throw std::runtime_error("Database unavailable");
    }

    const char* query =
        "SELECT full_name, email, COALESCE(phone, ''), specialization "
        "FROM doctors WHERE doctor_id = ?";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt || mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Query preparation failed");
    }

    MYSQL_BIND input[1]{};
    input[0].buffer_type = MYSQL_TYPE_LONG;
    input[0].buffer = &doctorId;

    if (mysql_stmt_bind_param(stmt, input) ||
        mysql_stmt_execute(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Doctor query failed");
    }

    char name[101]{};
    char email[255]{};
    char phone[16]{};
    char specialization[101]{};

    char* buffers[] = {name, email, phone, specialization};
    unsigned long capacities[] = {100, 254, 15, 100};
    unsigned long lengths[4]{};

    MYSQL_BIND output[4]{};

    for (int i = 0; i < 4; i++) {
        output[i].buffer_type = MYSQL_TYPE_STRING;
        output[i].buffer = buffers[i];
        output[i].buffer_length = capacities[i];
        output[i].length = &lengths[i];
    }

    if (mysql_stmt_bind_result(stmt, output) ||
        mysql_stmt_fetch(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Doctor record not found");
    }

    json result = {
        {"doctorId", doctorId},
        {"fullName", std::string(name, lengths[0])},
        {"email", std::string(email, lengths[1])},
        {"phone", std::string(phone, lengths[2])},
        {"specialization", std::string(specialization, lengths[3])}
    };

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return result;
}

// ---------------- DOCTOR APPOINTMENTS ----------------

json getDoctorAppointments(int doctorId) {

    MYSQL* conn = connectDatabase();

    if (!conn) {
        throw std::runtime_error("Database unavailable");
    }

    const char* query =
        "SELECT a.appointment_id, a.patient_id, "
        "p.full_name, p.email, p.phone, "
        "DATE_FORMAT(a.appointment_date, '%Y-%m-%d'), "
        "TIME_FORMAT(a.appointment_time, '%H:%i'), "
        "COALESCE(a.reason, ''), a.status "
        "FROM appointments a "
        "JOIN patients p ON a.patient_id = p.patient_id "
        "WHERE a.doctor_id = ? "
        "ORDER BY a.appointment_date DESC, a.appointment_time DESC";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt ||
        mysql_stmt_prepare(stmt, query, strlen(query))) {

        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);

        throw std::runtime_error("Appointment query preparation failed");
    }

    MYSQL_BIND input[1]{};

    input[0].buffer_type = MYSQL_TYPE_LONG;
    input[0].buffer = &doctorId;

    if (mysql_stmt_bind_param(stmt, input) ||
        mysql_stmt_execute(stmt) ||
        mysql_stmt_store_result(stmt)) {

        mysql_stmt_close(stmt);
        mysql_close(conn);

        throw std::runtime_error("Appointment query failed");
    }

    int appointmentId = 0;
    int patientId = 0;

    char name[101]{};
    char email[255]{};
    char phone[16]{};
    char date[11]{};
    char time[6]{};
    char reason[501]{};
    char status[20]{};

    unsigned long lengths[7]{};

    MYSQL_BIND output[9]{};

    output[0].buffer_type = MYSQL_TYPE_LONG;
    output[0].buffer = &appointmentId;

    output[1].buffer_type = MYSQL_TYPE_LONG;
    output[1].buffer = &patientId;

    char* buffers[] = {
        name, email, phone, date, time, reason, status
    };

    unsigned long capacities[] = {
        100, 254, 15, 10, 5, 500, 19
    };

    for (int i = 0; i < 7; i++) {
        output[i + 2].buffer_type = MYSQL_TYPE_STRING;
        output[i + 2].buffer = buffers[i];
        output[i + 2].buffer_length = capacities[i];
        output[i + 2].length = &lengths[i];
    }

    if (mysql_stmt_bind_result(stmt, output)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Appointment result binding failed");
    }

    json appointments = json::array();

    int fetchResult;

    while ((fetchResult = mysql_stmt_fetch(stmt)) == 0) {

        appointments.push_back({
            {"appointmentId", appointmentId},
            {"patientId", patientId},
            {"patientName", std::string(name, lengths[0])},
            {"patientEmail", std::string(email, lengths[1])},
            {"patientPhone", std::string(phone, lengths[2])},
            {"appointmentDate", std::string(date, lengths[3])},
            {"appointmentTime", std::string(time, lengths[4])},
            {"reason", std::string(reason, lengths[5])},
            {"status", std::string(status, lengths[6])}
        });
    }

    if (fetchResult != MYSQL_NO_DATA) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Appointment fetching failed");
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return appointments;
}
// ---------------- UPDATE APPOINTMENT STATUS ----------------

bool updateDoctorAppointment(
    int doctorId,
    int appointmentId,
    const std::string& newStatus
) {

    MYSQL* conn = connectDatabase();

    if (!conn) return false;

    const char* query =
        "UPDATE appointments SET status = ? "
        "WHERE appointment_id = ? "
        "AND doctor_id = ? "
        "AND ("
        " (status = 'Pending' AND ? IN ('Approved', 'Cancelled'))"
        " OR "
        " (status = 'Approved' AND ? IN ('Completed', 'Cancelled'))"
        ")";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt ||
        mysql_stmt_prepare(stmt, query, strlen(query))) {

        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    MYSQL_BIND bind[5]{};

    unsigned long statusLength =
        static_cast<unsigned long>(newStatus.size());

    for (int i : {0, 3, 4}) {
        bind[i].buffer_type = MYSQL_TYPE_STRING;
        bind[i].buffer = const_cast<char*>(newStatus.c_str());
        bind[i].buffer_length = statusLength;
        bind[i].length = &statusLength;
    }

    bind[1].buffer_type = MYSQL_TYPE_LONG;
    bind[1].buffer = &appointmentId;

    bind[2].buffer_type = MYSQL_TYPE_LONG;
    bind[2].buffer = &doctorId;

    bool success =
        mysql_stmt_bind_param(stmt, bind) == 0 &&
        mysql_stmt_execute(stmt) == 0 &&
        mysql_stmt_affected_rows(stmt) == 1;

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return success;
}
// ---------------- PATIENT APPOINTMENT FUNCTIONS ----------------

json getAvailableDoctors() {
    MYSQL* conn = connectDatabase();

    if (!conn) {
        throw std::runtime_error("Database unavailable");
    }

    const char* query =
        "SELECT doctor_id, full_name, specialization "
        "FROM doctors ORDER BY full_name";

    if (mysql_query(conn, query) != 0) {
        mysql_close(conn);
        throw std::runtime_error("Unable to load doctors");
    }

    MYSQL_RES* result = mysql_store_result(conn);

    if (!result) {
        mysql_close(conn);
        throw std::runtime_error("Unable to read doctors");
    }

    json doctors = json::array();
    MYSQL_ROW row;

    while ((row = mysql_fetch_row(result))) {
        doctors.push_back({
            {"doctorId", std::stoi(row[0])},
            {"fullName", row[1] ? row[1] : ""},
            {"specialization", row[2] ? row[2] : ""}
        });
    }

    mysql_free_result(result);
    mysql_close(conn);

    return doctors;
}

bool createPatientAppointment(
    int patientId,
    int doctorId,
    const std::string& date,
    const std::string& time,
    const std::string& reason,
    int& appointmentId
) {
    MYSQL* conn = connectDatabase();

    if (!conn) return false;

    const char* query =
        "INSERT INTO appointments "
        "(patient_id, doctor_id, appointment_date, "
        "appointment_time, reason, status) "
        "SELECT ?, ?, ?, ?, ?, 'Pending' "
        "WHERE ? >= CURDATE()";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt ||
        mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        return false;
    }

    MYSQL_BIND bind[6]{};

    unsigned long dateLength = date.size();
    unsigned long timeLength = time.size();
    unsigned long reasonLength = reason.size();

    bind[0].buffer_type = MYSQL_TYPE_LONG;
    bind[0].buffer = &patientId;

    bind[1].buffer_type = MYSQL_TYPE_LONG;
    bind[1].buffer = &doctorId;

    bind[2].buffer_type = MYSQL_TYPE_STRING;
    bind[2].buffer = const_cast<char*>(date.c_str());
    bind[2].buffer_length = dateLength;
    bind[2].length = &dateLength;

    bind[3].buffer_type = MYSQL_TYPE_STRING;
    bind[3].buffer = const_cast<char*>(time.c_str());
    bind[3].buffer_length = timeLength;
    bind[3].length = &timeLength;

    bind[4].buffer_type = MYSQL_TYPE_STRING;
    bind[4].buffer = const_cast<char*>(reason.c_str());
    bind[4].buffer_length = reasonLength;
    bind[4].length = &reasonLength;

    bind[5].buffer_type = MYSQL_TYPE_STRING;
    bind[5].buffer = const_cast<char*>(date.c_str());
    bind[5].buffer_length = dateLength;
    bind[5].length = &dateLength;

    bool success =
        mysql_stmt_bind_param(stmt, bind) == 0 &&
        mysql_stmt_execute(stmt) == 0 &&
        mysql_stmt_affected_rows(stmt) == 1;

    if (success) {
        appointmentId =
            static_cast<int>(mysql_stmt_insert_id(stmt));
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return success;
}

json getPatientAppointments(int patientId) {
    MYSQL* conn = connectDatabase();

    if (!conn) {
        throw std::runtime_error("Database unavailable");
    }

    const char* query =
        "SELECT a.appointment_id, d.full_name, d.specialization, "
        "DATE_FORMAT(a.appointment_date, '%Y-%m-%d'), "
        "TIME_FORMAT(a.appointment_time, '%H:%i'), "
        "COALESCE(a.reason, ''), a.status "
        "FROM appointments a "
        "JOIN doctors d ON a.doctor_id = d.doctor_id "
        "WHERE a.patient_id = ? "
        "ORDER BY a.appointment_date DESC, a.appointment_time DESC";

    MYSQL_STMT* stmt = mysql_stmt_init(conn);

    if (!stmt ||
        mysql_stmt_prepare(stmt, query, strlen(query))) {
        if (stmt) mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Appointment query preparation failed");
    }

    MYSQL_BIND input[1]{};
    input[0].buffer_type = MYSQL_TYPE_LONG;
    input[0].buffer = &patientId;

    if (mysql_stmt_bind_param(stmt, input) ||
        mysql_stmt_execute(stmt) ||
        mysql_stmt_store_result(stmt)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Unable to load patient appointments");
    }

    int appointmentId = 0;

    char doctorName[101]{};
    char specialization[101]{};
    char date[11]{};
    char time[6]{};
    char reason[501]{};
    char status[20]{};

    char* buffers[] = {
        doctorName, specialization, date,
        time, reason, status
    };

    unsigned long capacities[] = {
        100, 100, 10, 5, 500, 19
    };

    unsigned long lengths[6]{};

    MYSQL_BIND output[7]{};

    output[0].buffer_type = MYSQL_TYPE_LONG;
    output[0].buffer = &appointmentId;

    for (int i = 0; i < 6; i++) {
        output[i + 1].buffer_type = MYSQL_TYPE_STRING;
        output[i + 1].buffer = buffers[i];
        output[i + 1].buffer_length = capacities[i];
        output[i + 1].length = &lengths[i];
    }

    if (mysql_stmt_bind_result(stmt, output)) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Appointment result binding failed");
    }

    json appointments = json::array();
    int fetchResult;

    while ((fetchResult = mysql_stmt_fetch(stmt)) == 0) {
        appointments.push_back({
            {"appointmentId", appointmentId},
            {"doctorName", std::string(doctorName, lengths[0])},
            {"specialization", std::string(specialization, lengths[1])},
            {"appointmentDate", std::string(date, lengths[2])},
            {"appointmentTime", std::string(time, lengths[3])},
            {"reason", std::string(reason, lengths[4])},
            {"status", std::string(status, lengths[5])}
        });
    }

    if (fetchResult != MYSQL_NO_DATA) {
        mysql_stmt_close(stmt);
        mysql_close(conn);
        throw std::runtime_error("Appointment fetching failed");
    }

    mysql_stmt_close(stmt);
    mysql_close(conn);

    return appointments;
}
// ---------------- MAIN SERVER ----------------

int main() {
    std::cout << "Starting CarePlus Hospital Server..." << std::endl;

    MYSQL* testConnection = connectDatabase();

    if (!testConnection) {
        std::cerr << "Server startup stopped because database connection failed."
                  << std::endl;
        return 1;
    }

    mysql_close(testConnection);

    std::cout << "MySQL Database Connected Successfully!" << std::endl;

    httplib::Server server;

    // API HEALTH CHECK

    server.Get("/api/health", [](const httplib::Request&,
                                 httplib::Response& res) {
        sendJson(res, {
            {"success", true},
            {"message", "CarePlus backend connected"}
        });
    });

    // PATIENT REGISTRATION

    server.Post("/api/register", [](const httplib::Request& req,
                                    httplib::Response& res) {
        try {
            json body = json::parse(req.body);

            std::string fullName = body.value("fullName", "");
            std::string email = body.value("email", "");
            std::string phone = body.value("phone", "");
            std::string dob = body.value("dob", "");
            std::string gender = body.value("gender", "");
            std::string password = body.value("password", "");

            if (fullName.empty() || email.empty() ||
                phone.empty() || dob.empty() ||
                gender.empty() || password.empty()) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Please fill in all fields"}
                }, 400);
                return;
            }

            if (fullName.size() > 100 ||
                email.size() > 254 ||
                phone.size() != 10 ||
                !std::all_of(phone.begin(), phone.end(),
                    [](unsigned char c) { return std::isdigit(c); }) ||
                password.size() < 8 ||
                password.size() > 128) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Please check your registration details"}
                }, 400);
                return;
            }

            if (!std::regex_match(
                email,
                std::regex(R"(^[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}$)")
            )) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Please enter a valid email"}
                }, 400);
                return;
            }

            std::string passwordHash = hashPassword(password);
            unsigned int errorCode = 0;

            bool saved = savePatient(
                fullName, email, phone, dob,
                gender, passwordHash, errorCode
            );

            if (!saved) {
                if (errorCode == 1062) {
                    sendJson(res, {
                        {"success", false},
                        {"message", "This email is already registered"}
                    }, 409);
                } else {
                    sendJson(res, {
                        {"success", false},
                        {"message", "Registration failed. Please try again."}
                    }, 500);
                }
                return;
            }

            sendJson(res, {
                {"success", true},
                {"message", "Patient registered successfully"}
            }, 201);

        } catch (...) {
            sendJson(res, {
                {"success", false},
                {"message", "Invalid registration request"}
            }, 400);
        }
    });

    // PATIENT LOGIN

    server.Post("/api/patient/login",
        [](const httplib::Request& req, httplib::Response& res) {
        try {
            json body = json::parse(req.body);

            std::string email = body.value("email", "");
            std::string password = body.value("password", "");

            if (email.empty() || password.empty() ||
                email.size() > 254 || password.size() > 128) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Enter your email and password"}
                }, 400);
                return;
            }

            int patientId = -1;

            if (!verifyPatient(email, password, patientId)) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Invalid email or password"}
                }, 401);
                return;
            }

            std::string token = createSessionToken();

            cleanupSessions();

            {
                std::lock_guard<std::mutex> lock(sessionMutex);
                sessions[token] = {
                    patientId,
                    std::time(nullptr) + 3600
                };
            }

            res.set_header(
                "Set-Cookie",
                "careplus_session=" + token +
                "; HttpOnly; SameSite=Strict; Path=/; Max-Age=3600"
            );

            sendJson(res, {
                {"success", true},
                {"message", "Login successful"}
            });

        } catch (...) {
            sendJson(res, {
                {"success", false},
                {"message", "Unable to process login"}
            }, 400);
        }
    });

    // PATIENT DASHBOARD

    server.Get("/api/patient/me",
        [](const httplib::Request& req, httplib::Response& res) {
        int patientId = getAuthenticatedPatient(req);

        if (patientId < 0) {
            sendJson(res, {
                {"success", false},
                {"message", "Please log in again"}
            }, 401);
            return;
        }

        try {
            json patient = getPatientDetails(patientId);
            patient["success"] = true;
            sendJson(res, patient);
        } catch (...) {
            sendJson(res, {
                {"success", false},
                {"message", "Unable to load patient details"}
            }, 500);
        }
    });
// ---------------- GET AVAILABLE DOCTORS ----------------

server.Get("/api/doctors",
    [](const httplib::Request& req, httplib::Response& res) {

    int patientId = getAuthenticatedPatient(req);

    if (patientId < 0) {
        sendJson(res, {
            {"success", false},
            {"message", "Please log in again"}
        }, 401);
        return;
    }

    try {
        json doctors = getAvailableDoctors();

        sendJson(res, {
            {"success", true},
            {"doctors", doctors}
        });

    } catch (...) {
        sendJson(res, {
            {"success", false},
            {"message", "Unable to load doctors"}
        }, 500);
    }
});

// ---------------- BOOK PATIENT APPOINTMENT ----------------

server.Post("/api/patient/appointments",
    [](const httplib::Request& req, httplib::Response& res) {

    int patientId = getAuthenticatedPatient(req);

    if (patientId < 0) {
        sendJson(res, {
            {"success", false},
            {"message", "Please log in again"}
        }, 401);
        return;
    }

    try {
        json body = json::parse(req.body);

        if (!body.contains("doctorId") ||
            !body["doctorId"].is_number_integer() ||
            !body.contains("date") ||
            !body["date"].is_string() ||
            !body.contains("time") ||
            !body["time"].is_string() ||
            !body.contains("reason") ||
            !body["reason"].is_string()) {

            sendJson(res, {
                {"success", false},
                {"message", "Invalid appointment details"}
            }, 400);
            return;
        }

        int doctorId = body["doctorId"].get<int>();
        std::string date = body["date"].get<std::string>();
        std::string time = body["time"].get<std::string>();
        std::string reason = body["reason"].get<std::string>();

        if (doctorId <= 0 ||
            !std::regex_match(date, std::regex(R"(^\d{4}-\d{2}-\d{2}$)")) ||
            !std::regex_match(time, std::regex(R"(^\d{2}:\d{2}$)")) ||
            reason.empty() || reason.size() > 500) {

            sendJson(res, {
                {"success", false},
                {"message", "Please check your appointment details"}
            }, 400);
            return;
        }

        int appointmentId = 0;

        bool saved = createPatientAppointment(
            patientId,
            doctorId,
            date,
            time,
            reason,
            appointmentId
        );

        if (!saved) {
            sendJson(res, {
                {"success", false},
                {"message", "Booking failed. Check the doctor and appointment date."}
            }, 400);
            return;
        }

        sendJson(res, {
            {"success", true},
            {"message", "Appointment booked successfully"},
            {"appointmentId", appointmentId}
        }, 201);

    } catch (...) {
        sendJson(res, {
            {"success", false},
            {"message", "Unable to book appointment"}
        }, 400);
    }
});

// ---------------- GET PATIENT APPOINTMENTS ----------------

server.Get("/api/patient/appointments",
    [](const httplib::Request& req, httplib::Response& res) {

    int patientId = getAuthenticatedPatient(req);

    if (patientId < 0) {
        sendJson(res, {
            {"success", false},
            {"message", "Please log in again"}
        }, 401);
        return;
    }

    try {
        json appointments = getPatientAppointments(patientId);

        sendJson(res, {
            {"success", true},
            {"appointments", appointments}
        });

    } catch (...) {
        sendJson(res, {
            {"success", false},
            {"message", "Unable to load appointments"}
        }, 500);
    }
});
    // PATIENT LOGOUT

    server.Post("/api/patient/logout",
        [](const httplib::Request& req, httplib::Response& res) {
        std::string token = getCookie(req, "careplus_session");

        {
            std::lock_guard<std::mutex> lock(sessionMutex);
            sessions.erase(token);
        }

        res.set_header(
            "Set-Cookie",
            "careplus_session=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0"
        );

        sendJson(res, {
            {"success", true},
            {"message", "Logged out successfully"}
        });
    });


    // ---------------- DOCTOR LOGIN ----------------

    server.Post("/api/doctor/login",
        [](const httplib::Request& req, httplib::Response& res) {
        try {
            json body = json::parse(req.body);

            std::string email = body.value("email", "");
            std::string password = body.value("password", "");

            if (email.empty() || password.empty() ||
                email.size() > 254 || password.size() > 128) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Enter your email and password"}
                }, 400);
                return;
            }

            int doctorId = -1;

            if (!verifyDoctor(email, password, doctorId)) {
                sendJson(res, {
                    {"success", false},
                    {"message", "Invalid email or password"}
                }, 401);
                return;
            }

            std::string token = createSessionToken();

            cleanupDoctorSessions();

            {
                std::lock_guard<std::mutex> lock(doctorSessionMutex);
                doctorSessions[token] = {
                    doctorId,
                    std::time(nullptr) + 3600
                };
            }

            res.set_header(
                "Set-Cookie",
                "careplus_doctor_session=" + token +
                "; HttpOnly; SameSite=Strict; Path=/; Max-Age=3600"
            );

            sendJson(res, {
                {"success", true},
                {"message", "Doctor login successful"}
            });

        } catch (...) {
            sendJson(res, {
                {"success", false},
                {"message", "Unable to process login"}
            }, 400);
        }
    });
// ---------------- GET DOCTOR APPOINTMENTS ----------------

server.Get("/api/doctor/appointments",
    [](const httplib::Request& req, httplib::Response& res) {

    int doctorId = getAuthenticatedDoctor(req);

    if (doctorId < 0) {
        sendJson(res, {
            {"success", false},
            {"message", "Please log in again"}
        }, 401);
        return;
    }

    try {
        json appointments = getDoctorAppointments(doctorId);

        sendJson(res, {
            {"success", true},
            {"appointments", appointments}
        });

    } catch (...) {
        sendJson(res, {
            {"success", false},
            {"message", "Unable to load appointments"}
        }, 500);
    }
});
    // ---------------- DOCTOR DASHBOARD ----------------

    server.Get("/api/doctor/me",
        [](const httplib::Request& req, httplib::Response& res) {

        int doctorId = getAuthenticatedDoctor(req);

        if (doctorId < 0) {
            sendJson(res, {
                {"success", false},
                {"message", "Please log in again"}
            }, 401);
            return;
        }

        try {
            json doctor = getDoctorDetails(doctorId);
            doctor["success"] = true;
            sendJson(res, doctor);

        } catch (...) {
            sendJson(res, {
                {"success", false},
                {"message", "Unable to load doctor details"}
            }, 500);
        }
    });
// ---------------- UPDATE DOCTOR APPOINTMENT STATUS ----------------

server.Post("/api/doctor/appointments/status",
    [](const httplib::Request& req, httplib::Response& res) {

    int doctorId = getAuthenticatedDoctor(req);

    if (doctorId < 0) {
        sendJson(res, {
            {"success", false},
            {"message", "Please log in again"}
        }, 401);
        return;
    }

    try {
        json body = json::parse(req.body);

        if (!body.contains("appointmentId") ||
            !body["appointmentId"].is_number_integer() ||
            !body.contains("status") ||
            !body["status"].is_string()) {

            sendJson(res, {
                {"success", false},
                {"message", "Invalid appointment details"}
            }, 400);
            return;
        }

        int appointmentId = body["appointmentId"].get<int>();
        std::string status = body["status"].get<std::string>();

        if (appointmentId <= 0 ||
            (status != "Approved" &&
             status != "Cancelled" &&
             status != "Completed")) {

            sendJson(res, {
                {"success", false},
                {"message", "Invalid appointment status"}
            }, 400);
            return;
        }

        bool updated = updateDoctorAppointment(
            doctorId,
            appointmentId,
            status
        );

        if (!updated) {
            sendJson(res, {
                {"success", false},
                {"message", "Appointment not found or status cannot be changed"}
            }, 409);
            return;
        }

        sendJson(res, {
            {"success", true},
            {"message", "Appointment status updated successfully"}
        });

    } catch (...) {
        sendJson(res, {
            {"success", false},
            {"message", "Unable to update appointment"}
        }, 400);
    }
});
    // ---------------- DOCTOR LOGOUT ----------------

    server.Post("/api/doctor/logout",
        [](const httplib::Request& req, httplib::Response& res) {

        std::string token =
            getCookie(req, "careplus_doctor_session");

        {
            std::lock_guard<std::mutex> lock(doctorSessionMutex);
            doctorSessions.erase(token);
        }

        res.set_header(
            "Set-Cookie",
            "careplus_doctor_session=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0"
        );

        sendJson(res, {
            {"success", true},
            {"message", "Doctor logged out successfully"}
        });
    });


    // FRONTEND FILES

 if (!server.set_mount_point("/", "./frontend")) {
    std::cerr << "Could not mount frontend folder." << std::endl;
    return 1;
}

    const char* portEnv = std::getenv("PORT");

int port = 8080;

if (portEnv != nullptr) {
    port = std::stoi(portEnv);
}

std::cout << "----------------------------------" << std::endl;
std::cout << "CAREPLUS HOSPITAL SERVER STARTED" << std::endl;
std::cout << "Server running on port: " << port << std::endl;
std::cout << "----------------------------------" << std::endl;

server.listen("0.0.0.0", port);

    return 0;
}
