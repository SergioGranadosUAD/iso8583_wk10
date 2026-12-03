#include "database.hpp"

#include <utility>
#include <iostream>

static constexpr int MAX_TEXT_LENGTH = 1024; // Arbitrary limit to avoid abuse.

namespace payment_gateway {

Database::Database(const std::string& filename) {
    // TODO: sqlite3_open_v2(), busy_timeout, connection failure cleanup.
    // A connection must belong to one worker. Initialize WAL once for file DB.

    // Open the database connection
    int rc = sqlite3_open_v2(filename.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        std::string error_message = db_ ? sqlite3_errmsg(db_) : "Open failed";
        if(db_) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        throw DatabaseError("Failed to open database: " + error_message);
    }

    // Set busy timeout to 5000 ms
    sqlite3_busy_timeout(db_, 5000); 
    
    // Set the journal mode to WAL (Write-Ahead Logging) for better concurrency
    char* error = nullptr;
    rc = sqlite3_exec(db_, "PRAGMA journal_mode = WAL;", nullptr, nullptr, &error);
    if (rc != SQLITE_OK) {
        std::string error_message = error ? error : sqlite3_errmsg(db_);
        sqlite3_free(error);
        sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError("Failed to set journal mode to WAL: " + error_message);
    }
}

Database::~Database() noexcept {
    // TODO: close the owned connection; ensure all statements finalized first.

    // Close the database connection if it is open
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

Statement Database::prepare(const std::string& sql) {
    // TODO: sqlite3_prepare_v2; reject trailing SQL beyond one statement.

    // Create the statement, then prepare and check for errors.
    sqlite3_stmt* stmt(nullptr);
    int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to prepare statement: " + std::string(sqlite3_errmsg(db_)));
    }

    return Statement(stmt);
}

void Database::execute_trusted(const std::string& sql) {
    // TODO: sqlite3_exec; for fixed, application-controlled SQL only.

    // Execute the SQL statement directly, since it's trusted.
    char* error = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error);
    if (rc != SQLITE_OK) {
        std::string error_message = error ? error : sqlite3_errmsg(db_);
        sqlite3_free(error);
        throw DatabaseError("Failed to execute trusted SQL: " + error_message);
    }
}

Transaction Database::begin_transaction() {
    // TODO: BEGIN IMMEDIATE; construct a rollback-on-destruction guard.

    Transaction transaction(*this);

    // Execute the BEGIN IMMEDIATE statement to start a transaction, and mark the transaction as active
    execute_trusted("BEGIN IMMEDIATE");
    transaction.active_ = true;

    return transaction;
}

std::int64_t Database::last_insert_id() const {
    // TODO: sqlite3_last_insert_rowid.

    // Return the last inserted row ID for the database connection
    return sqlite3_last_insert_rowid(db_);
}

int Database::changes() const {
    // TODO: sqlite3_changes.

    // Return the number of rows changed by the last SQL statement
    return sqlite3_changes(db_);
}

Statement::Statement(sqlite3_stmt* statement) noexcept : statement_(statement) {}
Statement::~Statement() noexcept {
    // TODO: sqlite3_finalize(statement_). Must not throw.

    // Finalize the prepared statement if it is not null.
    if (statement_) {
        sqlite3_finalize(statement_);
        statement_ = nullptr;
    }
}

Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) {
    other.statement_ = nullptr;
}

Statement& Statement::operator=(Statement&& other) noexcept {
    // TODO: finalize currently owned statement before taking other's pointer.
    if (this != &other) { statement_ = other.statement_; other.statement_ = nullptr; }

    // Finalize the currently owned statement if it is not null
    if (statement_) {
        sqlite3_finalize(statement_);
    }
    return *this;
}

void Statement::bind(int index, std::int64_t value) {
    // TODO: sqlite3_bind_int64; validate index and return code.

    // Validate the index for binding; it must be greater than 0.
    if(index <= 0) {
        throw DatabaseError("Invalid index for binding: " + std::to_string(index));
    }

    // Bind the int64 value to the prepared statement at the specified index
    int rc = sqlite3_bind_int64(statement_, index, value);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to bind int64: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
}

void Statement::bind(int index, std::string_view value) {
    // TODO: sqlite3_bind_text(..., SQLITE_TRANSIENT), length check.
    
    // Validate the index for binding; it must be greater than 0.
    if(index <= 0) {
        throw DatabaseError("Invalid index for binding: " + std::to_string(index));
    }

    // Validate the length of the string value.
    if(value.size() > MAX_TEXT_LENGTH) {
        throw DatabaseError("String value exceeds maximum length for binding");
    }

    // Bind the string value to the prepared statement at the specified index
    int rc = sqlite3_bind_text(statement_, index, value.data(), value.size(), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to bind text: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
}

void Statement::bind_null(int index) {
    // TODO: sqlite3_bind_null.
    
    // Validate the index for binding; it must be greater than 0.
    if(index <= 0) {
        throw DatabaseError("Invalid index for binding: " + std::to_string(index));
    }

    // Bind a NULL value to the prepared statement at the specified index
    int rc = sqlite3_bind_null(statement_, index);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to bind null: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
}

void Statement::bind(std::string_view name, std::int64_t value) {
    // TODO: sqlite3_bind_parameter_index; reuse typed positional overload.

    // Validate the name for binding; it must not be empty.
    if(name.empty()) {
        throw DatabaseError("Invalid name for binding");
    }

    // Get the index of the parameter by its name
    int index = sqlite3_bind_parameter_index(statement_, name.data());
    if (index == 0) {
        throw DatabaseError("Parameter not found: " + std::string(name));
    }

    // Bind the int64 value to the prepared statement at the specified index
    bind(index, value);
}

void Statement::bind(std::string_view name, std::string_view value) {
    // TODO: sqlite3_bind_parameter_index; reuse typed positional overload.
    
    // Validate the name for binding; it must not be empty.
    if(name.empty()) {
        throw DatabaseError("Invalid name for binding");
    }

    // Get the index of the parameter by its name
    int index = sqlite3_bind_parameter_index(statement_, name.data());
    if (index == 0) {
        throw DatabaseError("Parameter not found: " + std::string(name));
    }

    // Bind the string value to the prepared statement at the specified index
    bind(index, value);
}

bool Statement::step() {
    // TODO: sqlite3_step: SQLITE_ROW/SQLITE_DONE/errors.

    // Execute the prepared statement and check the result
    int rc = sqlite3_step(statement_);
    if (rc == SQLITE_ROW) {
        // There is a row of data available
        return true;
    } else if (rc == SQLITE_DONE) {
        // The statement has finished executing
        return false; 
    } else {
        throw DatabaseError("Failed to step statement: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
}

std::int64_t Statement::column_int64(int column) const {
    // Retrieve the int64 value from the specified column of the current row
    if (column < 0 || column >= sqlite3_column_count(statement_)) {
        throw DatabaseError("Invalid column index: " + std::to_string(column));
    }
    return sqlite3_column_int64(statement_, column);
}

std::string Statement::column_text(int column) const {
    // Retrieve the text value from the specified column of the current row
    if (column < 0 || column >= sqlite3_column_count(statement_)) {
        throw DatabaseError("Invalid column index: " + std::to_string(column));
    }

    const unsigned char* text = sqlite3_column_text(statement_, column);
    if (text == nullptr) {
        throw DatabaseError("Failed to retrieve column text: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
    return std::string(reinterpret_cast<const char*>(text));
}

bool Statement::column_is_null(int column) const {
    // Check if the value in the specified column of the current row is null
    if (column < 0 || column >= sqlite3_column_count(statement_)) {
        throw DatabaseError("Invalid column index: " + std::to_string(column));
    }
    return sqlite3_column_type(statement_, column) == SQLITE_NULL;
}
void Statement::reset() {
    // TODO: sqlite3_reset + sqlite3_clear_bindings; check errors.

    // Reset the prepared statement to its initial state
    int rc = sqlite3_reset(statement_);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to reset statement: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }

    // Clear all bindings for the prepared statement
    rc = sqlite3_clear_bindings(statement_);
    if (rc != SQLITE_OK) {
        throw DatabaseError("Failed to clear bindings: " + std::string(sqlite3_errmsg(sqlite3_db_handle(statement_))));
    }
}

Transaction::Transaction(Database& database) : database_(&database), active_(true) {}
Transaction::~Transaction() noexcept {
    // TODO: ROLLBACK if active_ (must not throw; log safely if necessary).

    // If the transaction is still active, roll it back
    if (active_ && database_) {
        try {
            database_->execute_trusted("ROLLBACK");
        } catch (const DatabaseError& e) {
            // Log the error safely
            std::cerr << "Error rolling back transaction in destructor: " << e.what() << std::endl;
        }
        active_ = false;
    }
}

Transaction::Transaction(Transaction&& other) noexcept
    : database_(other.database_), active_(other.active_) {
    other.database_ = nullptr; other.active_ = false;
}

Transaction& Transaction::operator=(Transaction&& other) noexcept {
    // TODO: rollback own active transaction before taking ownership.

    // If the transaction is still active, roll it back
    if (active_ && database_) {
        try {
            database_->execute_trusted("ROLLBACK");
        } catch (const DatabaseError& e) {
            // Log the error safely
            std::cerr << "Error rolling back transaction in destructor: " << e.what() << std::endl;
        }
        active_ = false;
    }

    if (this != &other) {
        database_ = other.database_; active_ = other.active_;
        other.database_ = nullptr; other.active_ = false;
    }
    return *this;
}

void Transaction::commit() {
    // TODO: COMMIT; mark inactive only after successful commit.

    // Check if the transaction is active and has a valid database pointer
    if (!active_ || !database_) {
        throw DatabaseError("Cannot commit an inactive transaction");
    }

    // Execute the COMMIT statement to commit the transaction
    database_->execute_trusted("COMMIT");

    // Mark the transaction as inactive after a successful commit
    active_ = false;
}
void Transaction::rollback() {
    // TODO: ROLLBACK; mark inactive after successful rollback.

    // Check if the transaction is active and has a valid database pointer
    if (!active_ || !database_) {
        throw DatabaseError("Cannot rollback an inactive transaction");
    }

    // Execute the ROLLBACK statement to rollback the transaction
    database_->execute_trusted("ROLLBACK");

    // Mark the transaction as inactive after a successful rollback
    active_ = false;
}

} // namespace payment_gateway
