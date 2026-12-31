# Everything build.sh needs, so that nothing has to be installed on the computer: docker.sh
FROM ghcr.io/cirruslabs/android-sdk:36-ndk
USER root
RUN apt-get update && apt-get install -y --no-install-recommends build-essential curl python3 unzip && rm -rf /var/lib/apt/lists/*
ARG GRADLE=8.14.3
RUN curl -fsSL --retry 5 -o /tmp/g.zip https://services.gradle.org/distributions/gradle-$GRADLE-bin.zip && unzip -q /tmp/g.zip -d /opt && ln -s /opt/gradle-$GRADLE/bin/gradle /usr/local/bin/gradle && rm /tmp/g.zip
ENV RUSTUP_HOME=/opt/rustup CARGO_HOME=/opt/cargo PATH=/opt/cargo/bin:$PATH
RUN curl -fsSL https://sh.rustup.rs | sh -s -- -y --profile minimal --target aarch64-linux-android,x86_64-linux-android && chmod -R a+rwX /opt/cargo /opt/rustup
