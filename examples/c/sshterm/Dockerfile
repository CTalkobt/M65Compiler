# OpenSSH for sshterm's demo (demo.sh): a user "tester", password "Secret1"
# (an account of this container only), vi and the usual commands.
FROM alpine:latest
RUN apk add --no-cache openssh openssh-server-pam && \
    adduser -D -s /bin/sh tester && echo 'tester:Secret1' | chpasswd && \
    ssh-keygen -A && \
    printf 'PasswordAuthentication yes\nKbdInteractiveAuthentication no\n' >> /etc/ssh/sshd_config
CMD ["/usr/sbin/sshd", "-D", "-e"]
