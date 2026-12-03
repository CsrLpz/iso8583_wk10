#include "database.hpp"
#include <utility>

namespace payment_gateway {

Database::Database(const std::string& filename) {
    int rc = sqlite3_open_v2(filename.c_str(), &db_, 
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        std::string msg = db_ ? sqlite3_errmsg(db_) : "Unknown error";
        if (db_) sqlite3_close(db_);
        throw DatabaseError("Failed to open database: " + msg);
    }
    sqlite3_busy_timeout(db_, 5000);
    execute_trusted("PRAGMA journal_mode=WAL;");
}

Database::~Database() noexcept {
    if (db_) sqlite3_close(db_);
}

Statement Database::prepare(const std::string& sql) {
    sqlite3_stmt* stmt = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Prepare failed: " + std::string(sqlite3_errmsg(db_)));
    }
    return Statement(stmt);
}

void Database::execute_trusted(const std::string& sql) {
    char* err_msg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err_msg);
    if (rc != SQLITE_OK) {
        std::string msg = err_msg ? err_msg : "Unknown error";
        sqlite3_free(err_msg);
        throw DatabaseError("Exec failed: " + msg);
    }
}

std::int64_t Database::last_insert_id() const {
    return sqlite3_last_insert_rowid(db_);
}

int Database::changes() const {
    return sqlite3_changes(db_);
}

Statement::Statement(sqlite3_stmt* statement) noexcept : statement_(statement) {}
Statement::~Statement() noexcept { if (statement_) sqlite3_finalize(statement_); }
Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) { other.statement_ = nullptr; }
Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        if (statement_) sqlite3_finalize(statement_);
        statement_ = other.statement_;
        other.statement_ = nullptr;
    }
    return *this;
}

void Statement::bind(int index, std::int64_t value) {
    if (sqlite3_bind_int64(statement_, index, value) != SQLITE_OK) throw DatabaseError("Bind int64 failed");
}
void Statement::bind(int index, std::string_view value) {
    if (sqlite3_bind_text(statement_, index, value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT) != SQLITE_OK) throw DatabaseError("Bind text failed");
}
void Statement::bind_null(int index) {
    if (sqlite3_bind_null(statement_, index) != SQLITE_OK) throw DatabaseError("Bind null failed");
}
void Statement::bind(std::string_view name, std::int64_t value) {
    int index = sqlite3_bind_parameter_index(statement_, std::string(name).c_str());
    if (index == 0) throw DatabaseError("Unknown parameter: " + std::string(name));
    bind(index, value);
}
void Statement::bind(std::string_view name, std::string_view value) {
    int index = sqlite3_bind_parameter_index(statement_, std::string(name).c_str());
    if (index == 0) throw DatabaseError("Unknown parameter: " + std::string(name));
    bind(index, value);
}

bool Statement::step() {
    int rc = sqlite3_step(statement_);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    throw DatabaseError("Step failed: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
}

std::int64_t Statement::column_int64(int column) const { return sqlite3_column_int64(statement_, column); }
std::string Statement::column_text(int column) const {
    const unsigned char* text = sqlite3_column_text(statement_, column);
    return text ? std::string(reinterpret_cast<const char*>(text)) : "";
}
bool Statement::column_is_null(int column) const { return sqlite3_column_type(statement_, column) == SQLITE_NULL; }
void Statement::reset() {
    if (sqlite3_reset(statement_) != SQLITE_OK) throw DatabaseError("Reset failed");
    sqlite3_clear_bindings(statement_);
}

Transaction Database::begin_transaction() {
    execute_trusted("BEGIN IMMEDIATE;");
    return Transaction(*this);
}

Transaction::Transaction(Database& database) : database_(&database), active_(true) {}
Transaction::~Transaction() noexcept {
    if (active_ && database_) {
        try { database_->execute_trusted("ROLLBACK;"); } catch (...) {}
    }
}
Transaction::Transaction(Transaction&& other) noexcept : database_(other.database_), active_(other.active_) {
    other.database_ = nullptr; other.active_ = false;
}
Transaction& Transaction::operator=(Transaction&& other) noexcept {
    if (this != &other) {
        if (active_ && database_) { try { database_->execute_trusted("ROLLBACK;"); } catch (...) {} }
        database_ = other.database_; active_ = other.active_;
        other.database_ = nullptr; other.active_ = false;
    }
    return *this;
}
void Transaction::commit() {
    if (!active_ || !database_) throw DatabaseError("No active transaction");
    database_->execute_trusted("COMMIT;");
    active_ = false;
}
void Transaction::rollback() {
    if (!active_ || !database_) throw DatabaseError("No active transaction");
    database_->execute_trusted("ROLLBACK;");
    active_ = false;
}

} // namespace payment_gateway