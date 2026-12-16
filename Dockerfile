
FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive

WORKDIR /app

# Switch to a different Ubuntu mirror
RUN sed -i 's|archive.ubuntu.com/ubuntu|azure.archive.ubuntu.com/ubuntu|g' /etc/apt/sources.list.d/ubuntu.sources \
    && apt-get update \
    && apt-get install -y \
    g++ \
    make \
    ca-certificates \
    libcpp-httplib-dev \
    default-libmysqlclient-dev \
    nlohmann-json3-dev \
    libargon2-dev \
    libssl-dev \
    && rm -rf /var/lib/apt/lists/*

COPY . .

RUN g++ backend/main.cpp -o backend/hospital \
    -pthread \
    -lcpp-httplib \
    $(mysql_config --cflags --libs) \
    -largon2 \
    -lcrypto

EXPOSE 8080

CMD ["./backend/hospital"]
