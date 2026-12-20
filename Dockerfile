FROM mcr.microsoft.com/playwright:v1.57.0-noble

WORKDIR /app

COPY package.json package-lock.json* ./
RUN npm install --omit=dev

COPY server.js ./

ENV WIDTH=1024
ENV HEIGHT=600
ENV TARGET_URL=http://192.168.4.69:3000/
ENV PORT=3000
ENV FPS=1
ENV JPEG_QUALITY=100

EXPOSE 3000

CMD ["npm", "start"]
