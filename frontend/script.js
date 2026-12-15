
// ---------------- MESSAGE HELPER ----------------

function showMessage(element, message, success = false) {
    if (!element) return;

    element.textContent = message;
    element.style.color = success ? "green" : "red";
}

// ---------------- LOCAL DATE HELPER ----------------

function getLocalDate() {
    const now = new Date();
    const year = now.getFullYear();
    const month = String(now.getMonth() + 1).padStart(2, "0");
    const day = String(now.getDate()).padStart(2, "0");

    return `${year}-${month}-${day}`;
}

// ---------------- PATIENT REGISTRATION ----------------

const registerForm = document.getElementById("registerForm");

if (registerForm) {
    registerForm.addEventListener("submit", async function (event) {
        event.preventDefault();

        const fullName = document.getElementById("fullName").value.trim();
        const email = document.getElementById("email").value.trim();
        const phone = document.getElementById("phone").value.trim();
        const dob = document.getElementById("dob").value;
        const gender = document.getElementById("gender").value;
        const password = document.getElementById("password").value;
        const confirmPassword = document.getElementById("confirmPassword").value;

        let message = registerForm.querySelector(".form-message");

        if (!message) {
            message = document.createElement("p");
            message.className = "form-message";
            registerForm.appendChild(message);
        }

        if (password !== confirmPassword) {
            showMessage(message, "Passwords do not match.");
            return;
        }

        if (password.length < 8 || password.length > 128) {
            showMessage(message, "Password must contain 8 to 128 characters.");
            return;
        }

        try {
            const response = await fetch("/api/register", {
                method: "POST",
                headers: {
                    "Content-Type": "application/json"
                },
                body: JSON.stringify({
                    fullName,
                    email,
                    phone,
                    dob,
                    gender,
                    password
                })
            });

            const result = await response.json();

            showMessage(message, result.message, result.success);

            if (result.success) {
                registerForm.reset();
            }

        } catch (error) {
            showMessage(message, "Unable to connect to the server.");
        }
    });
}

// ---------------- PATIENT LOGIN ----------------

const loginForm = document.getElementById("patientLoginForm");

if (loginForm) {
    loginForm.addEventListener("submit", async function (event) {
        event.preventDefault();

        const email = document.getElementById("patientEmail").value.trim();
        const password = document.getElementById("patientPassword").value;
        const message = document.getElementById("loginMessage");

        showMessage(message, "Checking your login details...", true);

        try {
            const response = await fetch("/api/patient/login", {
                method: "POST",
                headers: {
                    "Content-Type": "application/json"
                },
                credentials: "same-origin",
                body: JSON.stringify({ email, password })
            });

            const result = await response.json();

            if (!response.ok || !result.success) {
                showMessage(message, result.message || "Login failed.");
                return;
            }

            window.location.href = "/patient-dashboard.html";

        } catch (error) {
            showMessage(message, "Unable to connect to the server.");
        }
    });
}

// ---------------- LOAD AVAILABLE DOCTORS ----------------

async function loadAvailableDoctors() {
    const doctorSelect = document.getElementById("appointmentDoctor");

    if (!doctorSelect) return;

    doctorSelect.replaceChildren();

    const defaultOption = document.createElement("option");
    defaultOption.value = "";
    defaultOption.textContent = "Loading doctors...";
    defaultOption.disabled = true;
    defaultOption.selected = true;

    doctorSelect.appendChild(defaultOption);

    try {
        const response = await fetch("/api/doctors", {
            method: "GET",
            credentials: "same-origin",
            cache: "no-store"
        });

        if (response.status === 401) {
            window.location.href = "/patient.html";
            return;
        }

        const data = await response.json();

        if (!response.ok || !data.success) {
            throw new Error(data.message || "Unable to load doctors.");
        }

        doctorSelect.replaceChildren();

        const placeholder = document.createElement("option");
        placeholder.value = "";
        placeholder.textContent = "Select a doctor";
        placeholder.disabled = true;
        placeholder.selected = true;

        doctorSelect.appendChild(placeholder);

        const doctors = data.doctors || [];

        if (doctors.length === 0) {
            placeholder.textContent = "No doctors available";
            return;
        }

        doctors.forEach(function (doctor) {
            const option = document.createElement("option");

            option.value = doctor.doctorId;
            option.textContent =
                doctor.fullName + " - " + doctor.specialization;

            doctorSelect.appendChild(option);
        });

    } catch (error) {
        doctorSelect.replaceChildren();

        const errorOption = document.createElement("option");
        errorOption.value = "";
        errorOption.textContent = "Unable to load doctors - Refresh page";
        errorOption.disabled = true;
        errorOption.selected = true;

        doctorSelect.appendChild(errorOption);

        showMessage(
            document.getElementById("appointmentFormMessage"),
            error.message || "Unable to load doctors."
        );
    }
}

// ---------------- PATIENT APPOINTMENT HISTORY ----------------

async function loadPatientAppointments() {
    const appointmentsList =
        document.getElementById("patientAppointmentsList");

    const message =
        document.getElementById("patientAppointmentsMessage");

    if (!appointmentsList) return;

    appointmentsList.replaceChildren();

    showMessage(message, "Loading your appointments...", true);

    try {
        const response = await fetch("/api/patient/appointments", {
            method: "GET",
            credentials: "same-origin",
            cache: "no-store"
        });

        if (response.status === 401) {
            window.location.href = "/patient.html";
            return;
        }

        const data = await response.json();

        if (!response.ok || !data.success) {
            throw new Error(data.message || "Unable to load appointments.");
        }

        const appointments = data.appointments || [];

        if (appointments.length === 0) {
            showMessage(message, "You have no appointments yet.", true);
            return;
        }

        showMessage(
            message,
            appointments.length + " appointment(s) found.",
            true
        );

        appointments.forEach(function (appointment) {
            const card = document.createElement("div");
            card.className = "appointment-card";

            const heading = document.createElement("h3");
            heading.textContent = appointment.doctorName;

            const details = document.createElement("div");
            details.className = "appointment-details";

            const fields = [
                ["Appointment ID", appointment.appointmentId],
                ["Specialization", appointment.specialization],
                ["Date", appointment.appointmentDate],
                ["Time", appointment.appointmentTime],
                ["Reason", appointment.reason || "Not provided"],
                ["Status", appointment.status]
            ];

            fields.forEach(function (field) {
                const paragraph = document.createElement("p");

                const strong = document.createElement("strong");
                strong.textContent = field[0] + ": ";

                const span = document.createElement("span");
                span.textContent = field[1] ?? "Not provided";

                paragraph.appendChild(strong);
                paragraph.appendChild(span);
                details.appendChild(paragraph);
            });

            card.appendChild(heading);
            card.appendChild(details);

            appointmentsList.appendChild(card);
        });

    } catch (error) {
        showMessage(
            message,
            error.message || "Unable to load appointments."
        );
    }
}

// ---------------- BOOK PATIENT APPOINTMENT ----------------

const appointmentForm = document.getElementById("appointmentForm");

if (appointmentForm) {
    const appointmentDate =
        document.getElementById("appointmentDate");

    if (appointmentDate) {
        appointmentDate.min = getLocalDate();
    }

    appointmentForm.addEventListener("submit", async function (event) {
        event.preventDefault();

        const doctorId =
            document.getElementById("appointmentDoctor").value;

        const date =
            document.getElementById("appointmentDate").value;

        const time =
            document.getElementById("appointmentTime").value;

        const reason =
            document.getElementById("appointmentReason").value.trim();

        const message =
            document.getElementById("appointmentFormMessage");

        if (!doctorId || !date || !time || !reason) {
            showMessage(message, "Please fill in all appointment details.");
            return;
        }

        if (date < getLocalDate()) {
            showMessage(message, "Please select today or a future date.");
            return;
        }

        showMessage(message, "Booking your appointment...", true);

        try {
            const response = await fetch("/api/patient/appointments", {
                method: "POST",
                headers: {
                    "Content-Type": "application/json"
                },
                credentials: "same-origin",
                body: JSON.stringify({
                    doctorId: Number(doctorId),
                    date,
                    time,
                    reason
                })
            });

            if (response.status === 401) {
                window.location.href = "/patient.html";
                return;
            }

            const data = await response.json();

            if (!response.ok || !data.success) {
                throw new Error(data.message || "Booking failed.");
            }

            showMessage(
                message,
                "Appointment booked successfully! Appointment ID: " +
                    data.appointmentId,
                true
            );

            appointmentForm.reset();

            if (appointmentDate) {
                appointmentDate.min = getLocalDate();
            }

            await loadAvailableDoctors();
            await loadPatientAppointments();

        } catch (error) {
            showMessage(
                message,
                error.message || "Unable to book appointment."
            );
        }
    });
}

// ---------------- REFRESH PATIENT APPOINTMENTS ----------------

const refreshPatientAppointmentsButton =
    document.getElementById("refreshPatientAppointments");

if (refreshPatientAppointmentsButton) {
    refreshPatientAppointmentsButton.addEventListener(
        "click",
        loadPatientAppointments
    );
}

// ---------------- PATIENT DASHBOARD ----------------

async function loadPatientDashboard() {
    const dashboard = document.getElementById("patientDashboard");

    if (!dashboard) return;

    try {
        const response = await fetch("/api/patient/me", {
            method: "GET",
            credentials: "same-origin",
            cache: "no-store"
        });

        if (response.status === 401) {
            window.location.href = "/patient.html";
            return;
        }

        const patient = await response.json();

        if (!response.ok || !patient.success) {
            throw new Error(patient.message || "Unable to load profile.");
        }

        const fields = {
            patientName: patient.fullName,
            profileName: patient.fullName,
            patientId: patient.patientId,
            patientEmail: patient.email,
            patientPhone: patient.phone,
            patientDob: patient.dob,
            patientGender: patient.gender
        };

        Object.entries(fields).forEach(function ([id, value]) {
            const element = document.getElementById(id);
            if (element) element.textContent = value ?? "";
        });

        // Load the appointment features after patient authentication.
        await Promise.all([
            loadAvailableDoctors(),
            loadPatientAppointments()
        ]);

    } catch (error) {
        alert("Unable to load your profile. Please log in again.");
        window.location.href = "/patient.html";
    }
}

loadPatientDashboard();

// ---------------- PATIENT LOGOUT ----------------

const logoutButton = document.getElementById("logoutButton");

if (logoutButton) {
    logoutButton.addEventListener("click", async function () {
        try {
            await fetch("/api/patient/logout", {
                method: "POST",
                credentials: "same-origin"
            });
        } finally {
            window.location.href = "/patient.html";
        }
    });
}

// ---------------- DOCTOR LOGIN ----------------

const doctorLoginForm = document.getElementById("doctorLoginForm");

if (doctorLoginForm) {
    doctorLoginForm.addEventListener("submit", async function (event) {
        event.preventDefault();

        const email = document.getElementById("email").value.trim();
        const password = document.getElementById("password").value;
        const message = document.getElementById("doctorLoginMessage");

        showMessage(message, "Logging in...", true);

        try {
            const response = await fetch("/api/doctor/login", {
                method: "POST",
                headers: {
                    "Content-Type": "application/json"
                },
                credentials: "include",
                body: JSON.stringify({ email, password })
            });

            const data = await response.json();

            if (data.success) {
                showMessage(message, "Login successful!", true);
                window.location.href = "doctor-dashboard.html";
            } else {
                showMessage(message, data.message || "Login failed.");
            }

        } catch (error) {
            showMessage(message, "Unable to connect to server.");
        }
    });
}

// ---------------- DOCTOR DASHBOARD ----------------

const doctorName = document.getElementById("doctorName");

if (doctorName) {
    async function loadDoctorDashboard() {
        const message =
            document.getElementById("doctorDashboardMessage");

        try {
            const response = await fetch("/api/doctor/me", {
                credentials: "include",
                cache: "no-store"
            });

            if (response.status === 401) {
                window.location.href = "doctor.html";
                return;
            }

            const data = await response.json();

            if (!response.ok || !data.success) {
                window.location.href = "doctor.html";
                return;
            }

            const fields = {
                doctorName: data.fullName,
                doctorId: data.doctorId,
                doctorEmail: data.email,
                doctorPhone: data.phone || "Not provided",
                doctorSpecialization: data.specialization
            };

            Object.entries(fields).forEach(function ([id, value]) {
                const element = document.getElementById(id);
                if (element) element.textContent = value ?? "";
            });

        } catch (error) {
            showMessage(message, "Unable to load doctor details.");
        }
    }

    loadDoctorDashboard();
}

// ---------------- DOCTOR APPOINTMENTS ----------------

async function loadDoctorAppointments() {
    const appointmentsList =
        document.getElementById("appointmentsList");

    const message =
        document.getElementById("appointmentsMessage");

    if (!appointmentsList) return;

    appointmentsList.replaceChildren();

    showMessage(message, "Loading appointments...", true);

    try {
        const response = await fetch("/api/doctor/appointments", {
            method: "GET",
            credentials: "include",
            cache: "no-store"
        });

        if (response.status === 401) {
            window.location.href = "doctor.html";
            return;
        }

        const data = await response.json();

        if (!response.ok || !data.success) {
            throw new Error(data.message || "Unable to load appointments.");
        }

        const appointments = data.appointments || [];

        if (appointments.length === 0) {
            showMessage(message, "No appointments found.", true);
            return;
        }

        showMessage(
            message,
            appointments.length + " appointment(s) found.",
            true
        );

        appointments.forEach(function (appointment) {
            const card = document.createElement("div");
            card.className = "appointment-card";

            const heading = document.createElement("h3");
            heading.textContent = appointment.patientName;

            const details = document.createElement("div");
            details.className = "appointment-details";

            const fields = [
                ["Appointment ID", appointment.appointmentId],
                ["Patient Email", appointment.patientEmail],
                ["Patient Phone", appointment.patientPhone],
                ["Date", appointment.appointmentDate],
                ["Time", appointment.appointmentTime],
                ["Reason", appointment.reason || "Not provided"]
            ];

            fields.forEach(function (field) {
                const paragraph = document.createElement("p");

                const strong = document.createElement("strong");
                strong.textContent = field[0] + ": ";

                const span = document.createElement("span");
                span.textContent = field[1] ?? "Not provided";

                paragraph.appendChild(strong);
                paragraph.appendChild(span);
                details.appendChild(paragraph);
            });

            const status = document.createElement("p");
            status.className = "status";
            status.textContent = "Status: " + appointment.status;

            const actions = document.createElement("div");
            actions.className = "appointment-actions";

            function createActionButton(label, newStatus, className) {
                const button = document.createElement("button");

                button.type = "button";
                button.textContent = label;
                button.className = "action-btn " + className;

                button.addEventListener("click", async function () {
                    await updateAppointmentStatus(
                        appointment.appointmentId,
                        newStatus
                    );
                });

                actions.appendChild(button);
            }

            if (appointment.status === "Pending") {
                createActionButton("Approve", "Approved", "approve-btn");
                createActionButton("Cancel", "Cancelled", "cancel-btn");

            } else if (appointment.status === "Approved") {
                createActionButton("Complete", "Completed", "complete-btn");
                createActionButton("Cancel", "Cancelled", "cancel-btn");
            }

            card.appendChild(heading);
            card.appendChild(details);
            card.appendChild(status);

            if (actions.children.length > 0) {
                card.appendChild(actions);
            }

            appointmentsList.appendChild(card);
        });

    } catch (error) {
        showMessage(message, error.message || "Unable to load appointments.");
    }
}

// ---------------- UPDATE APPOINTMENT STATUS ----------------

async function updateAppointmentStatus(appointmentId, newStatus) {
    const message =
        document.getElementById("appointmentsMessage");

    try {
        const response = await fetch(
            "/api/doctor/appointments/status",
            {
                method: "POST",
                headers: {
                    "Content-Type": "application/json"
                },
                credentials: "include",
                body: JSON.stringify({
                    appointmentId: appointmentId,
                    status: newStatus
                })
            }
        );

        if (response.status === 401) {
            window.location.href = "doctor.html";
            return;
        }

        const data = await response.json();

        if (!response.ok || !data.success) {
            throw new Error(data.message || "Unable to update appointment.");
        }

        showMessage(message, "Appointment updated successfully!", true);

        await loadDoctorAppointments();

    } catch (error) {
        showMessage(message, error.message || "Unable to update appointment.");
    }
}

// ---------------- REFRESH DOCTOR APPOINTMENTS ----------------

const refreshAppointmentsButton =
    document.getElementById("refreshAppointmentsButton");

if (refreshAppointmentsButton) {
    refreshAppointmentsButton.addEventListener(
        "click",
        loadDoctorAppointments
    );
}

loadDoctorAppointments();

// ---------------- DOCTOR LOGOUT ----------------

const doctorLogoutButton =
    document.getElementById("doctorLogoutButton");

if (doctorLogoutButton) {
    doctorLogoutButton.addEventListener("click", async function () {
        try {
            const response = await fetch("/api/doctor/logout", {
                method: "POST",
                credentials: "include"
            });

            const data = await response.json();

            if (data.success) {
                window.location.href = "doctor.html";
            } else {
                showMessage(
                    document.getElementById("doctorDashboardMessage"),
                    data.message || "Unable to log out."
                );
            }

        } catch (error) {
            showMessage(
                document.getElementById("doctorDashboardMessage"),
                "Unable to log out. Please try again."
            );
        }
    });
}
