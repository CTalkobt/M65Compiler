# OpenSSH for sshterm's demo (demo.sh): a user "tester", password "Secret1"
# (an account of this container only), vi and the usual commands; its
# authorized_keys has a test key's line (the seed $40 ... $5F:
# src/test/hw/sshkey_hw.c, #939).
FROM alpine:latest
RUN apk add --no-cache openssh openssh-server-pam && \
    adduser -D -s /bin/sh tester && echo 'tester:Secret1' | chpasswd && \
    ssh-keygen -A && \
    printf 'PasswordAuthentication yes\nKbdInteractiveAuthentication no\n' >> /etc/ssh/sshd_config && \
    mkdir -p /home/tester/.ssh && \
    echo 'ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAICVDuS/xCVURR2rcg2nbbdyTNmWhGXjdoUBO4QZsqVWd sshterm-demo' \
        > /home/tester/.ssh/authorized_keys && \
    chown -R tester /home/tester/.ssh && chmod 700 /home/tester/.ssh && chmod 600 /home/tester/.ssh/authorized_keys
CMD ["/usr/sbin/sshd", "-D", "-e"]
