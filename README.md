
# CarePlus – Hospital Management System

## Project Overview
CarePlus is a Hospital Management System developed to simplify basic hospital operations. It provides separate login facilities for patients and doctors and allows patients to book appointments while doctors can manage them.

## Technologies Used

- **Frontend:** HTML, CSS, JavaScript
- **Backend:** C++
- **Database:** MySQL
- **Development Environment:** Visual Studio Code, Ubuntu (WSL)

## Features

### Patient Module
- Patient registration and login.
- Patient dashboard.
- View profile information.
- View available doctors.
- Book appointments.
- View appointment history.
- Check appointment status.

### Doctor Module
- Doctor login.
- Doctor dashboard.
- View patient appointments.
- Approve appointments.
- Cancel appointments.
- Mark appointments as completed.

## Project Structure

```text
Hospital-Management-System/
│
├── backend/
│   └── main.cpp
│
├── database/
│   └── hospital.sql
│
├── frontend/
│   ├── index.html
│   ├── patient.html
│   ├── patient-dashboard.html
│   ├── doctor.html
│   ├── doctor-dashboard.html
│   ├── style.css
│   └── script.js
│
├── README.md
└── .env.example
```

## How to Run the Project

### 1. Clone or Download
Download the project to your computer.

### 2. Configure Database
- Install and start MySQL.
- Create the project database.
- Import the SQL file from the database folder.
- Configure database credentials in your `.env` file.

### 3. Compile the Backend

Open Ubuntu terminal in the project directory and run:

```bash
g++ backend/main.cpp -o backend/hospital -pthread -lcpp-httplib $(mysql_config --cflags --libs) -largon2 -lcrypto
```

### 4. Start the Backend

Load environment variables:

```bash
set -a
source .env
set +a
export DB_HOST=$(ip route | awk '/default/ {print $3}')
```

Start the server:

```bash
./backend/hospital
```

### 5. Open the Website

Visit:

http://127.0.0.1:8080/

## Project Objective

The main objective of CarePlus is to provide a simple digital platform for managing patient accounts, doctor access and appointment scheduling.

## Future Scope

- Staff management module.
- Online billing and payment.
- Medical record management.
- Appointment reminders.
- Improved security and access control.

## Developed By

**Navya Agrawal**

Hospital Management System – College Project
